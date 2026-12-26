package com.holopengin.instantjpdict

import android.content.Intent
import android.graphics.Bitmap
import android.graphics.Matrix
import android.net.Uri
import android.os.Bundle
import android.util.Log
import android.view.View
import java.util.concurrent.Executors

/** Shared/camera image reader with rotate-and-re-OCR chrome rendered by Blood. */
class ShareImageActivity : MainActivity() {
    override val launchKind: Int
        get() = if (intent?.getBooleanExtra(EXTRA_CAMERA_CAPTURE, false) == true) 4 else 1

    private val lock = Object()
    private var baseBitmap: Bitmap? = null
    private var targetTurns = 0
    private var renderedTurns = 0
    private var rotateScheduled = false
    private var destroyed = false
    private val rotateWorker = Executors.newSingleThreadExecutor { runnable ->
        Thread(runnable, "bjp-share-rotate").apply { isDaemon = true }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val uri = sharedImageUri(intent)
        if (uri == null) {
            finish()
            return
        }
        val maxSide = maxOf(resources.displayMetrics.widthPixels, resources.displayMetrics.heightPixels)
        val view = bloodView
        if (view == null) {
            finish()
            return
        }
        val startDecode = {
            if (!destroyed) decodeInitial(uri, maxSide)
        }
        if (view.isAttachedToWindow) {
            startDecode()
        } else {
            view.addOnAttachStateChangeListener(object : View.OnAttachStateChangeListener {
                override fun onViewAttachedToWindow(v: View) {
                    v.removeOnAttachStateChangeListener(this)
                    startDecode()
                }
                override fun onViewDetachedFromWindow(v: View) {}
            })
        }
    }

    private fun decodeInitial(uri: Uri, maxSide: Int) {
        Thread {
            val bitmap = HostBridge.decodeUriBitmap(uri, maxSide) ?: run {
                Log.w(TAG, "shared image decode failed")
                runOnUiThread { finish() }
                return@Thread
            }
            val bytes = HostBridge.encodeBitmapFrame(bitmap)
            if (bytes == null) {
                bitmap.recycle()
                runOnUiThread { finish() }
                return@Thread
            }
            synchronized(lock) {
                if (destroyed) {
                    bitmap.recycle()
                    return@Thread
                }
                baseBitmap = bitmap
                renderedTurns = 0
            }
            val view = bloodView
            if (view == null || !view.postEvent(101, bytes)) {
                Log.w(TAG, "shared image view unavailable")
                runOnUiThread { finish() }
                return@Thread
            }
            requestPendingRotationIfNeeded()
        }.start()
    }

    private fun sharedImageUri(intent: Intent?): Uri? {
        if (intent?.action != Intent.ACTION_SEND) return null
        @Suppress("DEPRECATION")
        return intent.getParcelableExtra(Intent.EXTRA_STREAM)
    }

    fun requestRotate(clockwise: Boolean) {
        synchronized(lock) {
            if (destroyed) return
            targetTurns = ((targetTurns + if (clockwise) 1 else 3) % 4 + 4) % 4
            if (!rotateScheduled) {
                rotateScheduled = true
                try {
                    rotateWorker.execute { drainRotations() }
                } catch (t: Throwable) {
                    rotateScheduled = false
                    Log.w(TAG, "share rotate worker rejected job", t)
                }
            }
        }
    }

    private fun requestPendingRotationIfNeeded() {
        synchronized(lock) {
            if (baseBitmap != null && targetTurns != renderedTurns && !rotateScheduled) {
                rotateScheduled = true
                try {
                    rotateWorker.execute { drainRotations() }
                } catch (_: Throwable) {
                    rotateScheduled = false
                }
            }
        }
    }

    private fun drainRotations() {
        while (true) {
            val base: Bitmap
            val target: Int
            synchronized(lock) {
                val current = baseBitmap
                if (current == null || targetTurns == renderedTurns) {
                    rotateScheduled = false
                    return
                }
                base = current
                target = targetTurns
            }
            val rotated = rotateBitmap(base, target) ?: run {
                synchronized(lock) {
                    renderedTurns = target
                    if (targetTurns == target) rotateScheduled = false
                }
                continue
            }
            val upToDate: Boolean
            synchronized(lock) {
                renderedTurns = target
                upToDate = targetTurns == target
                if (upToDate) rotateScheduled = false
            }
            if (!upToDate) {
                if (rotated !== base) rotated.recycle()
                continue
            }
            val bytes = HostBridge.encodeBitmapFrame(rotated)
            if (rotated !== base) rotated.recycle()
            if (bytes != null && !destroyed) {
                val view = bloodView
                if (view == null || !view.postEvent(109, bytes)) {
                    Log.w(TAG, "share rotation frame unavailable")
                }
            }
        }
    }

    private fun rotateBitmap(source: Bitmap, turns: Int): Bitmap? {
        val normalized = ((turns % 4) + 4) % 4
        if (normalized == 0) return source
        return try {
            val matrix = Matrix().apply { postRotate(normalized * 90f) }
            Bitmap.createBitmap(source, 0, 0, source.width, source.height, matrix, true)
        } catch (t: Throwable) {
            Log.w(TAG, "share rotate failed", t)
            null
        }
    }

    override fun onDestroy() {
        val old = synchronized(lock) {
            destroyed = true
            val b = baseBitmap
            baseBitmap = null
            b
        }
        if (old != null) {
            try {
                rotateWorker.execute { old.recycle() }
            } catch (_: Throwable) {
                old.recycle()
            }
        }
        rotateWorker.shutdown()
        super.onDestroy()
    }

    companion object {
        const val EXTRA_CAMERA_CAPTURE = "camera_capture"
        private const val TAG = "BjPdictShare"
    }
}
