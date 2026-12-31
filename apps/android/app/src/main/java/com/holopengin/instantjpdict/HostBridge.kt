package com.holopengin.instantjpdict

import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import android.media.ExifInterface
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.util.Log
import org.bloodlang.ui.BloodView
import java.io.File
import java.io.FileOutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

/** JNI entry points for the Blood cdylib (`jp.android.Host.Android`). */
object HostBridge {
    private const val TAG = "BjPdictHost"
    private const val REQ_PICK_FILE = 4101
    private const val REQ_SAVE_FILE = 4102

    @Volatile private var appContext: Context? = null
    @Volatile private var currentActivity: Activity? = null
    @Volatile private var currentService: OcrAccessibilityService? = null
    @Volatile private var currentView: BloodView? = null
    @Volatile private var launchKind: Int = 0
    @Volatile private var launchText: String = ""
    @Volatile private var extracting: Boolean = false
    private var pendingLatch: CountDownLatch? = null
    @Volatile private var pendingResult: String? = null
    @Volatile private var pendingSaveUri: Uri? = null
    @Volatile private var pendingSavePath: String? = null
    private val main = Handler(Looper.getMainLooper())

    @JvmStatic fun init(context: Context) {
        if (appContext == null) appContext = context.applicationContext
    }

    @JvmStatic fun attachActivity(activity: Activity?) {
        currentActivity = activity
        if (activity != null) init(activity)
    }

    @JvmStatic fun detachActivity(activity: Activity?) {
        if (currentActivity === activity) currentActivity = null
    }

    @JvmStatic fun attachService(service: OcrAccessibilityService?) {
        currentService = service
        if (service != null) init(service)
    }

    @JvmStatic fun attachView(view: BloodView?) {
        currentView = view
        if (view != null) init(view.context)
    }

    @JvmStatic fun detachView(view: BloodView?) {
        if (currentView === view) currentView = null
    }

    @JvmStatic fun setLaunch(kind: Int, text: String) {
        launchKind = kind
        launchText = text
    }

    @JvmStatic fun launchKind(): Int = launchKind
    @JvmStatic fun launchText(): String = launchText

    @JvmStatic fun filesDir(): String {
        val ctx = appContext ?: return "/data/data/com.holopengin.instantjpdict/files"
        val dir = ctx.filesDir
        if (!dir.exists()) dir.mkdirs()
        return dir.absolutePath
    }

    private val assetLock = Object()

    private fun assetVersion(ctx: Context): String {
        return try {
            val manager = ctx.packageManager
            val info = if (Build.VERSION.SDK_INT >= 33) {
                manager.getPackageInfo(ctx.packageName, PackageManager.PackageInfoFlags.of(0))
            } else {
                @Suppress("DEPRECATION")
                manager.getPackageInfo(ctx.packageName, 0)
            }
            "${info.longVersionCode}:${info.lastUpdateTime}"
        } catch (_: Throwable) {
            "unknown"
        }
    }

    private fun assetReady(root: File, version: String): Boolean = try {
        val marker = File(root, ".asset-version")
        marker.isFile && marker.readText() == version
    } catch (_: Throwable) {
        false
    }

    @JvmStatic fun assetsDir(): String {
        val ctx = appContext ?: return "assets"
        val root = File(ctx.filesDir, "assets")
        val version = assetVersion(ctx)
        if (assetReady(root, version)) return root.absolutePath
        var mine = false
        while (!mine) {
            synchronized(assetLock) {
                if (assetReady(root, version)) return root.absolutePath
                if (!extracting) {
                    extracting = true
                    mine = true
                } else {
                    try {
                        assetLock.wait(20)
                    } catch (_: InterruptedException) {
                        Thread.currentThread().interrupt()
                        return root.absolutePath
                    }
                }
            }
        }
        try {
            extractAssets(ctx, root, version)
        } finally {
            synchronized(assetLock) {
                extracting = false
                assetLock.notifyAll()
            }
        }
        return root.absolutePath
    }

    private fun extractAssets(ctx: Context, root: File, version: String) {
        val tmp = File(ctx.filesDir, "assets.tmp-${System.nanoTime()}")
        val old = File(ctx.filesDir, "assets.old")
        try {
            tmp.deleteRecursively()
            tmp.mkdirs()
            for (dir in listOf("PP-OCRv6_small_ncnn", "kana_size")) {
                copyAssetDir(ctx, dir, File(tmp, dir))
            }
            File(tmp, ".asset-version").writeText(version)
            old.deleteRecursively()
            if (root.exists() && !root.renameTo(old)) root.deleteRecursively()
            if (!tmp.renameTo(root)) {
                tmp.deleteRecursively()
                if (old.exists()) old.renameTo(root)
                throw IllegalStateException("asset promotion failed")
            }
            old.deleteRecursively()
        } catch (t: Throwable) {
            tmp.deleteRecursively()
            if (!root.exists() && old.exists()) old.renameTo(root)
            Log.w(TAG, "asset extraction failed", t)
        }
    }

    private fun copyAssetDir(ctx: Context, path: String, dest: File) {
        val children = try { ctx.assets.list(path) } catch (_: Throwable) { null }
        if (children == null || children.isEmpty()) {
            dest.parentFile?.mkdirs()
            ctx.assets.open(path).use { input ->
                FileOutputStream(dest).use { output -> input.copyTo(output, 65536) }
            }
            return
        }
        dest.mkdirs()
        for (child in children) copyAssetDir(ctx, "$path/$child", File(dest, child))
    }

    @JvmStatic fun readAsset(path: String): ByteArray? {
        val ctx = appContext ?: return null
        return try {
            ctx.assets.open(path).use { it.readBytes() }
        } catch (_: Throwable) {
            null
        }
    }

    @JvmStatic fun clipboardWrite(label: String, value: String) {
        val ctx = appContext ?: return
        try {
            val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
            cm.setPrimaryClip(ClipData.newPlainText(label.ifBlank { "InstantJPDict" }, value))
        } catch (t: Throwable) {
            Log.w(TAG, "clipboard write failed", t)
        }
    }

    @JvmStatic fun clipboardRead(): String? {
        val ctx = appContext ?: return null
        return try {
            val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
            cm.primaryClip?.getItemAt(0)?.coerceToText(ctx)?.toString()
        } catch (_: Throwable) {
            null
        }
    }

    @JvmStatic fun fetch(url: String, dest: String): Boolean {
        return try {
            val connection = (URL(url).openConnection() as HttpURLConnection).apply {
                connectTimeout = 15000
                readTimeout = 60000
                instanceFollowRedirects = true
            }
            try {
                val code = connection.responseCode
                if (code !in 200..299) return false
                val out = File(dest)
                out.parentFile?.mkdirs()
                connection.inputStream.use { input ->
                    FileOutputStream(out).use { output -> input.copyTo(output, 65536) }
                }
                true
            } finally {
                connection.disconnect()
            }
        } catch (t: Throwable) {
            Log.w(TAG, "download failed: $url", t)
            false
        }
    }

    @JvmStatic fun startCatalogFetch(id: String, url: String, dest: String, expectedBytes: Long): Boolean {
        val idBytes = id.toByteArray(Charsets.UTF_8)
        Thread {
            var ok = false
            val out = File(dest)
            try {
                val connection = (URL(url).openConnection() as HttpURLConnection).apply {
                    connectTimeout = 15000
                    readTimeout = 60000
                    instanceFollowRedirects = true
                    setRequestProperty("User-Agent", "InstantJPDict/1.0")
                }
                try {
                    val code = connection.responseCode
                    if (code in 200..299) {
                        val expected = if (expectedBytes > 0L) expectedBytes else connection.contentLengthLong
                        val total = expected.coerceAtLeast(0L)
                        out.parentFile?.mkdirs()
                        connection.inputStream.use { input ->
                            FileOutputStream(out).use { output ->
                                val buffer = ByteArray(65536)
                                var done = 0L
                                var last = 0L
                                while (true) {
                                    val n = input.read(buffer)
                                    if (n <= 0) break
                                    output.write(buffer, 0, n)
                                    done += n
                                    val now = System.currentTimeMillis()
                                    if (now - last >= 80L || (total > 0L && done >= total)) {
                                        last = now
                                        postCatalogProgress(idBytes, done, total)
                                    }
                                }
                            }
                        }
                        ok = true
                    }
                } finally {
                    connection.disconnect()
                }
            } catch (t: Throwable) {
                Log.w(TAG, "catalog download failed: $url", t)
                out.delete()
            }
            val payload = ByteArray(1 + idBytes.size)
            payload[0] = if (ok) 1 else 0
            System.arraycopy(idBytes, 0, payload, 1, idBytes.size)
            currentView?.postEvent(104, payload)
        }.start()
        return true
    }

    private fun postCatalogProgress(idBytes: ByteArray, done: Long, total: Long) {
        val view = currentView ?: return
        val payload = ByteBuffer.allocate(16 + idBytes.size).order(ByteOrder.LITTLE_ENDIAN)
        payload.putLong(done)
        payload.putLong(total)
        payload.put(idBytes)
        view.postEvent(103, payload.array())
    }

    @JvmStatic private external fun nativeCatalogVerifyImport(id: String): Boolean
    @JvmStatic private external fun nativeCatalogRemove(id: String): Boolean
    @JvmStatic private external fun nativeOcrRun(payload: ByteArray, host: Long, token: Long): Int
    @JvmStatic private external fun nativeEnsureGlossIndex(): Boolean
    @JvmStatic private external fun nativeManualSearch(query: String, token: Long): Boolean
    private val catalogWorker = java.util.concurrent.Executors.newSingleThreadExecutor { runnable ->
        Thread(runnable, "bjp-catalog").apply { isDaemon = true }
    }
    private val glossWorker = java.util.concurrent.Executors.newSingleThreadExecutor { runnable ->
        Thread(runnable, "bjp-gloss-index").apply { isDaemon = true }
    }
    private val manualSearchWorker = java.util.concurrent.Executors.newSingleThreadExecutor { runnable ->
        Thread(runnable, "bjp-manual-search").apply { isDaemon = true }
    }
    private class ManualSearchJob(val query: String, val token: Long)
    private val manualSearchLock = Object()
    private var pendingManualSearch: ManualSearchJob? = null
    private var manualSearchActive = false

    @JvmStatic fun startManualSearch(query: String, token: Long): Boolean {
        val job = ManualSearchJob(query, token)
        synchronized(manualSearchLock) {
            pendingManualSearch = job
            if (!manualSearchActive) {
                manualSearchActive = true
                try {
                    manualSearchWorker.execute { manualSearchDrain() }
                } catch (t: Throwable) {
                    manualSearchActive = false
                    pendingManualSearch = null
                    Log.w(TAG, "manual search worker rejected job", t)
                    return false
                }
            }
        }
        return true
    }

    private fun manualSearchDrain() {
        while (true) {
            val job: ManualSearchJob? = synchronized(manualSearchLock) {
                val next = pendingManualSearch
                pendingManualSearch = null
                if (next == null) manualSearchActive = false
                next
            }
            if (job == null) return
            try {
                // Short debounce: typing bursts coalesce to the latest query.
                Thread.sleep(80L)
                val superseded = synchronized(manualSearchLock) { pendingManualSearch != null }
                if (superseded) continue
                nativeManualSearch(job.query, job.token)
            } catch (t: Throwable) {
                Log.w(TAG, "manual search worker failed", t)
                val payload = ByteBuffer.allocate(9).order(ByteOrder.LITTLE_ENDIAN)
                payload.putLong(job.token)
                payload.put(0)
                manualSearchDone(payload.array())
            }
        }
    }

    @JvmStatic fun manualSearchDone(payload: ByteArray): Boolean {
        val view = currentView ?: return false
        return view.postEvent(110, payload)
    }
    private var glossIndexBusy = false

    @JvmStatic fun startGlossIndex(): Boolean {
        synchronized(this) {
            if (glossIndexBusy) return true
            glossIndexBusy = true
        }
        return try {
            glossWorker.execute {
                try {
                    nativeEnsureGlossIndex()
                } catch (t: Throwable) {
                    Log.w(TAG, "gloss index worker failed", t)
                } finally {
                    synchronized(this) { glossIndexBusy = false }
                }
            }
            true
        } catch (t: Throwable) {
            synchronized(this) { glossIndexBusy = false }
            Log.w(TAG, "gloss index worker rejected job", t)
            false
        }
    }
    private class OcrJob(val payload: ByteArray, val host: Long, val token: Long)
    private val ocrLock = Object()
    private var pendingOcr: OcrJob? = null
    private var ocrActive = false
    private val ocrWorker = java.util.concurrent.Executors.newSingleThreadExecutor { runnable ->
        Thread(runnable, "bjp-ocr").apply { isDaemon = true }
    }

    @JvmStatic fun startOcr(payload: ByteArray, host: Long, token: Long): Boolean {
        val copy = payload.clone()
        synchronized(ocrLock) {
            pendingOcr = OcrJob(copy, host, token)
            if (!ocrActive) {
                ocrActive = true
                try {
                    ocrWorker.execute { ocrDrain() }
                } catch (t: Throwable) {
                    ocrActive = false
                    pendingOcr = null
                    Log.w(TAG, "OCR worker rejected job", t)
                    return false
                }
            }
        }
        return true
    }

    private fun ocrDrain() {
        while (true) {
            val job: OcrJob? = synchronized(ocrLock) {
                val next = pendingOcr
                pendingOcr = null
                if (next == null) ocrActive = false
                next
            }
            if (job == null) return
            try {
                nativeOcrRun(job.payload, job.host, job.token)
            } catch (t: Throwable) {
                Log.w(TAG, "OCR worker failed", t)
            }
        }
    }

    @JvmStatic fun ocrDone(payload: ByteArray): Boolean {
        val view = currentView ?: return false
        return view.postEvent(108, payload)
    }

    @JvmStatic fun startCatalogImport(id: String): Boolean {
        catalogWorker.execute {
            try {
                nativeCatalogVerifyImport(id)
            } catch (t: Throwable) {
                Log.w(TAG, "catalog import thread failed: $id", t)
                catalogDone(id, 0, "Import failed unexpectedly.")
            }
        }
        return true
    }

    @JvmStatic fun startCatalogRemove(id: String): Boolean {
        catalogWorker.execute {
            try {
                nativeCatalogRemove(id)
            } catch (t: Throwable) {
                Log.w(TAG, "catalog remove thread failed: $id", t)
                catalogDone(id, 2, "Could not remove the dictionary.")
            }
        }
        return true
    }

    @JvmStatic fun catalogProgress(id: String, phase: String, progress: Float): Boolean {
        val view = currentView ?: return false
        val idBytes = id.toByteArray(Charsets.UTF_8)
        val phaseBytes = phase.toByteArray(Charsets.UTF_8)
        val payload = ByteBuffer.allocate(8 + idBytes.size + phaseBytes.size).order(ByteOrder.LITTLE_ENDIAN)
        payload.putInt(idBytes.size)
        payload.putFloat(progress)
        payload.put(idBytes)
        payload.put(phaseBytes)
        return view.postEvent(106, payload.array())
    }

    @JvmStatic fun catalogDone(id: String, status: Int, message: String): Boolean {
        val view = currentView ?: return false
        val idBytes = id.toByteArray(Charsets.UTF_8)
        val msgBytes = message.toByteArray(Charsets.UTF_8)
        val payload = ByteBuffer.allocate(9 + idBytes.size + msgBytes.size).order(ByteOrder.LITTLE_ENDIAN)
        payload.put(status.coerceIn(0, 255).toByte())
        payload.putInt(idBytes.size)
        payload.putInt(msgBytes.size)
        payload.put(idBytes)
        payload.put(msgBytes)
        return view.postEvent(107, payload.array())
    }

    private fun orientBitmap(source: Bitmap, orientation: Int): Bitmap {
        val degrees = when (orientation) {
            ExifInterface.ORIENTATION_ROTATE_90, ExifInterface.ORIENTATION_TRANSPOSE -> 90
            ExifInterface.ORIENTATION_ROTATE_180 -> 180
            ExifInterface.ORIENTATION_ROTATE_270, ExifInterface.ORIENTATION_TRANSVERSE -> -90
            else -> 0
        }
        val flipH = orientation == ExifInterface.ORIENTATION_FLIP_HORIZONTAL ||
            orientation == ExifInterface.ORIENTATION_TRANSPOSE ||
            orientation == ExifInterface.ORIENTATION_TRANSVERSE
        val flipV = orientation == ExifInterface.ORIENTATION_FLIP_VERTICAL
        if (degrees == 0 && !flipH && !flipV) return source
        val matrix = android.graphics.Matrix()
        if (degrees != 0) matrix.postRotate(degrees.toFloat())
        if (flipH) matrix.postScale(-1f, 1f)
        if (flipV) matrix.postScale(1f, -1f)
        val out = Bitmap.createBitmap(source, 0, 0, source.width, source.height, matrix, true)
        if (out !== source) source.recycle()
        return out
    }

    private fun bitmapToFrame(source: Bitmap): ByteArray {
        val bitmap = if (source.config == Bitmap.Config.ARGB_8888) source else source.copy(Bitmap.Config.ARGB_8888, false)
        val w = bitmap.width
        val h = bitmap.height
        val pixels = IntArray(w * h)
        bitmap.getPixels(pixels, 0, w, 0, 0, w, h)
        if (bitmap !== source) bitmap.recycle()
        val out = ByteArray(8 + w * h * 4)
        val header = ByteBuffer.wrap(out).order(ByteOrder.LITTLE_ENDIAN)
        header.putInt(w)
        header.putInt(h)
        var at = 8
        for (p in pixels) {
            out[at++] = ((p shr 16) and 0xFF).toByte()
            out[at++] = ((p shr 8) and 0xFF).toByte()
            out[at++] = (p and 0xFF).toByte()
            out[at++] = ((p ushr 24) and 0xFF).toByte()
        }
        return out
    }

    @JvmStatic fun encodeBitmapFrame(source: Bitmap): ByteArray? {
        return try {
            bitmapToFrame(source)
        } catch (t: Throwable) {
            Log.w(TAG, "frame encode failed", t)
            null
        }
    }

    private fun readStreamOrientation(uri: Uri): Int = try {
        val ctx = appContext ?: return ExifInterface.ORIENTATION_NORMAL
        ctx.contentResolver.openInputStream(uri)?.use {
            ExifInterface(it).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)
        } ?: ExifInterface.ORIENTATION_NORMAL
    } catch (_: Throwable) {
        ExifInterface.ORIENTATION_NORMAL
    }

    @JvmStatic fun decodeUriBitmap(uri: Uri, maxSide: Int): Bitmap? {
        val ctx = appContext ?: return null
        return try {
            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            ctx.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, bounds) }
            if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return null
            val target = maxSide.coerceAtLeast(256)
            val longest = maxOf(bounds.outWidth, bounds.outHeight)
            var sample = 1
            while (longest / sample > target) sample *= 2
            val opts = BitmapFactory.Options().apply {
                inSampleSize = sample
                inPreferredConfig = Bitmap.Config.ARGB_8888
            }
            val raw = ctx.contentResolver.openInputStream(uri)?.use {
                BitmapFactory.decodeStream(it, null, opts)
            } ?: return null
            orientBitmap(raw, readStreamOrientation(uri))
        } catch (t: Throwable) {
            Log.w(TAG, "decode uri bitmap failed", t)
            null
        }
    }

    @JvmStatic fun decodeFile(path: String): ByteArray? {
        return try {
            val raw = BitmapFactory.decodeFile(path) ?: return null
            val orientation = try {
                ExifInterface(path).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)
            } catch (_: Throwable) { ExifInterface.ORIENTATION_NORMAL }
            val bitmap = orientBitmap(raw, orientation)
            bitmapToFrame(bitmap)
        } catch (t: Throwable) {
            Log.w(TAG, "decode failed: $path", t)
            null
        }
    }

    @JvmStatic fun decodeUriFrame(uri: Uri): ByteArray? {
        return try {
            val bitmap = decodeUriBitmap(uri, 2400) ?: return null
            bitmapToFrame(bitmap)
        } catch (t: Throwable) {
            Log.w(TAG, "decode uri failed", t)
            null
        }
    }

    @JvmStatic fun shareRotate(clockwise: Boolean): Boolean {
        return try {
            val activity = currentActivity as? ShareImageActivity ?: return false
            activity.requestRotate(clockwise)
            true
        } catch (t: Throwable) {
            Log.w(TAG, "share rotate failed", t)
            false
        }
    }

    @JvmStatic fun captureFrame(): ByteArray? {
        val service = currentService ?: return null
        return service.captureFrameBlocking()
    }

    @JvmStatic fun openUrl(url: String): Boolean {
        val ctx = appContext ?: return false
        return try {
            val intent = Intent(Intent.ACTION_VIEW, Uri.parse(url)).apply {
                if (ctx !is Activity) addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            }
            ctx.startActivity(intent)
            true
        } catch (t: Throwable) {
            Log.w(TAG, "openUrl failed", t)
            false
        }
    }

    @JvmStatic fun openAccessibilitySettings(): Boolean {
        val ctx = appContext ?: return false
        val flags = if (ctx is Activity) 0 else Intent.FLAG_ACTIVITY_NEW_TASK
        val detail = Intent("android.settings.ACCESSIBILITY_DETAILS_SETTINGS").apply {
            putExtra(
                "android.intent.extra.COMPONENT_NAME",
                android.content.ComponentName(
                    ctx.packageName,
                    "com.holopengin.instantjpdict.OcrAccessibilityService",
                ),
            )
            addFlags(flags)
        }
        return try {
            ctx.startActivity(detail)
            true
        } catch (t: Throwable) {
            try {
                ctx.startActivity(Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS).addFlags(flags))
                true
            } catch (t2: Throwable) {
                Log.w(TAG, "accessibility settings failed", t2)
                false
            }
        }
    }

    @JvmStatic fun globalGamepadShortcutEnabled(): Boolean {
        val ctx = appContext ?: return false
        return try {
            val text = File(ctx.filesDir, "settings.json").readText()
            org.json.JSONObject(text)
                .optJSONObject("gamepad")
                ?.optBoolean("global_shortcut_enabled", false) == true
        } catch (_: Throwable) {
            false
        }
    }

    @JvmStatic fun openFeedback(): Boolean {
        val ctx = currentActivity ?: appContext ?: return false
        return try {
            Feedback.launch(
                ctx,
                Feedback.emailIntent(
                    ctx,
                    subject = "InstantJPDict feedback",
                    body = Feedback.feedbackBody(ctx),
                ),
                chooserTitle = "Send feedback",
            )
            true
        } catch (t: Throwable) {
            Log.w(TAG, "feedback launch failed", t)
            false
        }
    }

    @JvmStatic fun shareText(text: String): Boolean {
        val ctx = appContext ?: return false
        return try {
            val intent = Intent(Intent.ACTION_SEND).apply {
                type = "text/plain"
                putExtra(Intent.EXTRA_TEXT, text)
                if (ctx !is Activity) addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            }
            ctx.startActivity(Intent.createChooser(intent, "Share"))
            true
        } catch (t: Throwable) {
            Log.w(TAG, "share failed", t)
            false
        }
    }

    @JvmStatic fun finishActivity(): Boolean {
        val activity = currentActivity ?: return false
        activity.runOnUiThread { activity.finish() }
        return true
    }

    @JvmStatic fun closeOverlay(): Boolean {
        val service = currentService
        if (service != null && service.hasOverlay()) {
            service.removeOverlay()
            return true
        }
        return finishActivity()
    }

    @JvmStatic fun openCamera(): Boolean {
        val activity = currentActivity ?: return false
        return try {
            activity.startActivity(Intent(activity, ProtoCameraActivity::class.java))
            true
        } catch (t: Throwable) {
            Log.w(TAG, "open camera failed", t)
            false
        }
    }

    @JvmStatic fun pickFile(title: String, extensions: String): String? {
        val activity = currentActivity ?: return null
        val mime = if (extensions.contains("zip")) "application/zip" else "*/*"
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = mime
        }
        return runDialog(activity, REQ_PICK_FILE, intent)
    }

    @JvmStatic fun saveFile(defaultName: String, extensions: String): String? {
        val activity = currentActivity ?: return null
        val ext = extensions.split(',').firstOrNull { it.isNotBlank() }?.trim() ?: "txt"
        val mime = if (ext == "csv") "text/csv" else "application/octet-stream"
        val intent = Intent(Intent.ACTION_CREATE_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = mime
            putExtra(Intent.EXTRA_TITLE, defaultName)
        }
        val latch = CountDownLatch(1)
        pendingLatch = latch
        pendingResult = null
        pendingSaveUri = null
        pendingSavePath = null
        main.post {
            try {
                activity.startActivityForResult(intent, REQ_SAVE_FILE)
            } catch (t: Throwable) {
                Log.w(TAG, "save dialog failed", t)
                pendingResult = null
                pendingSaveUri = null
                latch.countDown()
            }
        }
        try { latch.await(120, TimeUnit.SECONDS) } catch (_: InterruptedException) {}
        val uri = pendingSaveUri ?: return null
        val name = pendingResult ?: return null
        val dir = File(activity.cacheDir, "exports").apply { mkdirs() }
        val out = File(dir, name)
        pendingSavePath = out.absolutePath
        return out.absolutePath
    }

    @JvmStatic fun commitSave(path: String): Boolean {
        val ctx = appContext ?: return false
        val uri = pendingSaveUri ?: return false
        val expected = pendingSavePath
        if (expected != null && expected != path) return false
        return try {
            val source = File(path)
            if (!source.isFile) return false
            ctx.contentResolver.openOutputStream(uri, "wt")?.use { out ->
                source.inputStream().use { input -> input.copyTo(out, 65536) }
            } ?: return false
            source.delete()
            true
        } catch (t: Throwable) {
            Log.w(TAG, "save publish failed", t)
            false
        } finally {
            pendingSaveUri = null
            pendingSavePath = null
        }
    }

    private fun runDialog(activity: Activity, requestCode: Int, intent: Intent): String? {
        val latch = CountDownLatch(1)
        pendingLatch = latch
        pendingResult = null
        main.post {
            try {
                activity.startActivityForResult(intent, requestCode)
            } catch (t: Throwable) {
                Log.w(TAG, "dialog failed", t)
                pendingResult = null
                latch.countDown()
            }
        }
        try { latch.await(120, TimeUnit.SECONDS) } catch (_: InterruptedException) {}
        return pendingResult
    }

    fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        if (requestCode != REQ_PICK_FILE && requestCode != REQ_SAVE_FILE) return
        val latch = pendingLatch ?: return
        try {
            if (resultCode == Activity.RESULT_OK && data != null) {
                val uri = data.data
                if (requestCode == REQ_PICK_FILE && uri != null) {
                    val ctx = appContext
                    if (ctx != null) {
                        val dir = File(ctx.cacheDir, "imports").apply { mkdirs() }
                        val out = File(dir, "picked.zip")
                        ctx.contentResolver.openInputStream(uri)?.use { input ->
                            FileOutputStream(out).use { output -> input.copyTo(output, 65536) }
                        }
                        pendingResult = out.absolutePath
                    }
                } else if (requestCode == REQ_SAVE_FILE) {
                    val name = data.getStringExtra(Intent.EXTRA_TITLE) ?: "export.txt"
                    pendingSaveUri = data.data
                    pendingResult = name
                }
            } else {
                pendingResult = null
                if (requestCode == REQ_SAVE_FILE) pendingSaveUri = null
            }
        } catch (t: Throwable) {
            Log.w(TAG, "activity result failed", t)
            pendingResult = null
            if (requestCode == REQ_SAVE_FILE) pendingSaveUri = null
        } finally {
            latch.countDown()
        }
    }
}
