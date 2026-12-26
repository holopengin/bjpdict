package com.holopengin.instantjpdict

import android.app.Application
import android.content.Context
import android.content.Intent
import android.os.Process
import android.util.Log
import java.io.File
import java.time.OffsetDateTime
import java.time.format.DateTimeFormatter
import kotlin.system.exitProcess

/** Capture uncaught exceptions, persist a bounded report, and show CrashReportActivity. */
object CrashReporter {
    private const val TAG = "InstantJPDictCrash"
    private const val DIR = "crashes"
    private const val MAX_FILES = 5
    private const val LOOP_WINDOW_MS = 20_000L

    fun install(app: Application) {
        val previous = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { thread, throwable ->
            val captured = try {
                val looping = recentReport(crashDir(app))
                val file = writeCrashFile(app, thread, throwable)
                prune(app, keep = file)
                if (looping) {
                    Log.w(TAG, "crash loop: report written, not starting another screen")
                } else {
                    app.startActivity(
                        CrashReportActivity.intent(app, file)
                            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                    )
                }
                !looping
            } catch (t: Throwable) {
                Log.e(TAG, "could not capture the crash", t)
                false
            }
            if (captured) {
                Process.killProcess(Process.myPid())
                exitProcess(10)
            } else {
                previous?.uncaughtException(thread, throwable)
            }
        }
    }

    private fun recentReport(dir: File): Boolean {
        val now = System.currentTimeMillis()
        return dir.listFiles()?.any { now - it.lastModified() < LOOP_WINDOW_MS } == true
    }

    fun crashDir(context: Context): File = File(context.cacheDir, DIR)

    fun writeCrashFile(context: Context, thread: Thread, throwable: Throwable): File {
        val dir = crashDir(context).apply { mkdirs() }
        val file = File(dir, "crash-${System.currentTimeMillis()}.txt")
        file.writeText(
            crashText(
                time = OffsetDateTime.now().format(DateTimeFormatter.ISO_OFFSET_DATE_TIME),
                app = Feedback.appVersion(context),
                device = Feedback.deviceInfo(),
                threadName = thread.name,
                process = "${context.packageName} (pid ${Process.myPid()})",
                stackTrace = Log.getStackTraceString(throwable),
            )
        )
        return file
    }

    internal fun crashText(
        time: String,
        app: String,
        device: String,
        threadName: String,
        process: String,
        stackTrace: String,
    ): String = buildString {
        appendLine("InstantJPDict crash report")
        appendLine("Time: $time")
        appendLine("App: $app")
        appendLine("Device: $device")
        appendLine("Thread: $threadName")
        appendLine("Process: $process")
        appendLine()
        appendLine(stackTrace.trimEnd())
    }

    private fun prune(context: Context, keep: File) {
        val files = crashDir(context).listFiles()
            ?.sortedByDescending { it.lastModified() }
            ?: return
        files.drop(MAX_FILES).forEach { if (it != keep) it.delete() }
    }
}
