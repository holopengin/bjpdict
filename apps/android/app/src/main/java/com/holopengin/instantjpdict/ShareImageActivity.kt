package com.holopengin.instantjpdict

import android.content.Intent
import android.os.Bundle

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
        return HostBridge.decodeUriFrame(uri)
    }
}
