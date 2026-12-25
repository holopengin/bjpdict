package com.holopengin.instantjpdict

import android.app.Activity
import android.content.Intent
import android.graphics.Color
import android.os.Bundle
import org.bloodlang.ui.BloodView

open class MainActivity : Activity() {
    protected open val launchKind: Int get() = 0
    protected open val launchText: String get() = ""
    protected var bloodView: BloodView? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        HostBridge.init(applicationContext)
        HostBridge.attachActivity(this)
        HostBridge.setLaunch(launchKind, launchText)
        if (launchKind == 0) handleIntent(intent)
        System.loadLibrary("bjpdict")
        window.statusBarColor = Color.TRANSPARENT
        window.navigationBarColor = Color.TRANSPARENT
        val view = BloodView(this)
        view.setId(R.id.blood)
        view.setDarkStatusBarIcons(false)
        setContentView(view)
        bloodView = view
        HostBridge.attachView(view)
    }

    override fun onResume() {
        super.onResume()
        HostBridge.attachActivity(this)
        bloodView?.let { HostBridge.attachView(it) }
    }

    private fun handleIntent(intent: Intent?) {
        when (intent?.action) {
            "com.holopengin.instantjpdict.action.OPEN_CAMERA" ->
                startActivity(Intent(this, ProtoCameraActivity::class.java))
            "com.holopengin.instantjpdict.action.OPEN_LOOKUP" ->
                startActivity(Intent(this, ManualLookupActivity::class.java))
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        handleIntent(intent)
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        HostBridge.onActivityResult(requestCode, resultCode, data)
    }

    override fun onDestroy() {
        HostBridge.detachView(bloodView)
        HostBridge.attachActivity(null)
        super.onDestroy()
    }
}
