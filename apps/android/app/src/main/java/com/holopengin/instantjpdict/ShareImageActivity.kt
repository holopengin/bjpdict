package com.holopengin.instantjpdict

import android.content.Intent
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.os.Bundle
import java.nio.ByteBuffer
import java.nio.ByteOrder

class ShareImageActivity : MainActivity() {
    override val launchKind: Int get() = 1

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        Thread {
            val bytes = decodeSharedImage() ?: return@Thread
            bloodView?.postEvent(101, bytes)
        }.start()
    }

    private fun decodeSharedImage(): ByteArray? {
        val uri = intent?.getParcelableExtra<android.net.Uri>(Intent.EXTRA_STREAM) ?: return null
        return try {
            val source = contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it) } ?: return null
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
            out
        } catch (_: Throwable) {
            null
        }
    }
}
