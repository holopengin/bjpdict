package com.holopengin.instantjpdict

import android.content.Intent

class ManualLookupActivity : MainActivity() {
    override val launchKind: Int get() = 2
    override val launchText: String
        get() = intent?.getCharSequenceExtra(Intent.EXTRA_PROCESS_TEXT)?.toString()
            ?: intent?.getStringExtra(Intent.EXTRA_TEXT) ?: ""
}
