package com.holopengin.instantjpdict

import android.accessibilityservice.AccessibilityButtonController
import android.accessibilityservice.AccessibilityService
import android.accessibilityservice.AccessibilityServiceInfo
import android.content.Context
import android.graphics.Bitmap
import android.graphics.PixelFormat
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import android.view.Gravity
import android.view.KeyEvent
import android.view.WindowManager
import android.view.accessibility.AccessibilityEvent
import org.bloodlang.ui.BloodView
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicReference

class OcrAccessibilityService : AccessibilityService() {
    private var overlay: BloodView? = null
    private val pressedKeys = HashSet<Int>()
    private var lastGlobalTriggerMs = 0L
    private val main = Handler(Looper.getMainLooper())
    private val wm: WindowManager get() = getSystemService(WindowManager::class.java)
    private var buttonRegistered = false
    private val buttonCallback = object : AccessibilityButtonController.AccessibilityButtonCallback() {
        override fun onClicked(controller: AccessibilityButtonController) {
            toggleOverlay()
        }
    }

    override fun onServiceConnected() {
        super.onServiceConnected()
        HostBridge.attachService(this)
        serviceInfo = (serviceInfo ?: AccessibilityServiceInfo()).apply {
            eventTypes = AccessibilityEvent.TYPE_WINDOW_STATE_CHANGED
            feedbackType = AccessibilityServiceInfo.FEEDBACK_VISUAL
            flags = AccessibilityServiceInfo.FLAG_REQUEST_FILTER_KEY_EVENTS or
                AccessibilityServiceInfo.FLAG_REQUEST_ACCESSIBILITY_BUTTON
            // Keep the system accessibility button registered while this
            // service is the active accessibility shortcut target.
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                try {
                    getAccessibilityButtonController().registerAccessibilityButtonCallback(buttonCallback)
                    buttonRegistered = true
                } catch (t: Throwable) {
                    Log.w(TAG, "accessibility button registration failed", t)
                }
            }
        }
    }

    override fun onDestroy() {
        pressedKeys.clear()
        if (buttonRegistered) {
            try {
                getAccessibilityButtonController().unregisterAccessibilityButtonCallback(buttonCallback)
            } catch (t: Throwable) {
                Log.w(TAG, "accessibility button unregistration failed", t)
            }
            buttonRegistered = false
        }
        removeOverlay()
        HostBridge.attachService(null)
        super.onDestroy()
    }

    override fun onAccessibilityEvent(event: AccessibilityEvent?) {}
    override fun onInterrupt() {}

    override fun onKeyEvent(event: KeyEvent?): Boolean {
        val keyEvent = event ?: return super.onKeyEvent(event)
        val view = overlay
        if (view != null) {
            if (keyEvent.keyCode == KeyEvent.KEYCODE_BACK || isGamepadKey(keyEvent.keyCode)) {
                return if (view.dispatchKeyEvent(keyEvent)) true else super.onKeyEvent(keyEvent)
            }
            return super.onKeyEvent(keyEvent)
        }
        if (keyEvent.keyCode == KeyEvent.KEYCODE_BUTTON_L1 || keyEvent.keyCode == KeyEvent.KEYCODE_BUTTON_R1) {
            if (!HostBridge.globalGamepadShortcutEnabled()) {
                pressedKeys.clear()
                return super.onKeyEvent(keyEvent)
            }
            when (keyEvent.action) {
                KeyEvent.ACTION_DOWN -> {
                    pressedKeys.add(keyEvent.keyCode)
                    if (pressedKeys.contains(KeyEvent.KEYCODE_BUTTON_L1) &&
                        pressedKeys.contains(KeyEvent.KEYCODE_BUTTON_R1)) {
                        val now = SystemClock.uptimeMillis()
                        if (now - lastGlobalTriggerMs > 1500L) {
                            lastGlobalTriggerMs = now
                            pressedKeys.clear()
                            showOverlay()
                            return true
                        }
                    }
                }
                KeyEvent.ACTION_UP -> pressedKeys.remove(keyEvent.keyCode)
            }
        }
        return super.onKeyEvent(keyEvent)
    }

    private fun isGamepadKey(keyCode: Int): Boolean = when (keyCode) {
        KeyEvent.KEYCODE_DPAD_UP,
        KeyEvent.KEYCODE_DPAD_DOWN,
        KeyEvent.KEYCODE_DPAD_LEFT,
        KeyEvent.KEYCODE_DPAD_RIGHT,
        KeyEvent.KEYCODE_DPAD_CENTER,
        KeyEvent.KEYCODE_ENTER,
        KeyEvent.KEYCODE_BACK,
        KeyEvent.KEYCODE_ESCAPE,
        KeyEvent.KEYCODE_BUTTON_A,
        KeyEvent.KEYCODE_BUTTON_B,
        KeyEvent.KEYCODE_BUTTON_L1,
        KeyEvent.KEYCODE_BUTTON_L2,
        KeyEvent.KEYCODE_BUTTON_R1,
        KeyEvent.KEYCODE_BUTTON_R2 -> true
        else -> false
    }

    private fun toggleOverlay() {
        if (overlay != null) {
            removeOverlay()
        } else {
            showOverlay()
        }
    }

    fun showOverlay() {
        if (overlay != null) return
        pressedKeys.clear()
        HostBridge.init(applicationContext)
        HostBridge.attachService(this)
        HostBridge.setLaunch(3, "")
        System.loadLibrary("bjpdict")
        val view = BloodView(this, BloodView.Blending.LINEAR, BloodView.SurfaceMode.TRANSLUCENT)
        view.setId(R.id.blood)
        val params = WindowManager.LayoutParams().apply {
            type = WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY
            format = PixelFormat.TRANSLUCENT
            flags = WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN or
                WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS
            width = WindowManager.LayoutParams.MATCH_PARENT
            height = WindowManager.LayoutParams.MATCH_PARENT
            gravity = Gravity.FILL
            softInputMode = WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE
            layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }
        try {
            wm.addView(view, params)
            overlay = view
            HostBridge.attachView(view)
            Thread {
                val frame = captureFrameBlocking()
                if (frame != null) view.postEvent(101, frame)
            }.start()
        } catch (t: Throwable) {
            Log.w(TAG, "overlay window refused", t)
            overlay = null
        }
    }

    fun hasOverlay(): Boolean = overlay != null

    fun removeOverlay() {
        val view = overlay ?: return
        pressedKeys.clear()
        overlay = null
        HostBridge.detachView(view)
        val remove = Runnable {
            try {
                if (view.isAttachedToWindow) wm.removeViewImmediate(view)
            } catch (t: Throwable) {
                Log.w(TAG, "overlay removal failed", t)
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) remove.run() else main.post(remove)
    }

    fun captureFrameBlocking(): ByteArray? {
        if (Build.VERSION.SDK_INT < 30) return null
        val latch = CountDownLatch(1)
        val result = AtomicReference<ByteArray?>(null)
        try {
            takeScreenshot(
                android.view.Display.DEFAULT_DISPLAY,
                main::post,
                object : TakeScreenshotCallback {
                    override fun onSuccess(screenshot: ScreenshotResult) {
                        try {
                            val hw = Bitmap.wrapHardwareBuffer(screenshot.hardwareBuffer, screenshot.colorSpace)
                            if (hw != null) result.set(bitmapToFrame(hw))
                        } catch (t: Throwable) {
                            Log.w(TAG, "screenshot copy failed", t)
                        } finally {
                            try { screenshot.hardwareBuffer.close() } catch (_: Throwable) {}
                            latch.countDown()
                        }
                    }

                    override fun onFailure(errorCode: Int) {
                        Log.w(TAG, "takeScreenshot failed: $errorCode")
                        latch.countDown()
                    }
                }
            )
            latch.await(5, TimeUnit.SECONDS)
        } catch (t: Throwable) {
            Log.w(TAG, "takeScreenshot unavailable", t)
        }
        return result.get()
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

    private companion object {
        const val TAG = "BjPdictAccessibility"
    }
}
