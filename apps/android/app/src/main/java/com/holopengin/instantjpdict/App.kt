package com.holopengin.instantjpdict

import android.app.Application

class App : Application() {
    override fun onCreate() {
        super.onCreate()
        HostBridge.init(this)
        CrashReporter.install(this)
    }
}
