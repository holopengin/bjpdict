package com.holopengin.instantjpdict

import android.app.Activity
import android.app.AlertDialog
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.pm.ResolveInfo
import android.net.Uri
import android.os.Build
import java.io.File

/**
 * The one place the maintainer's address, the diagnostics block and the
 * email-intent shape live. Both the "Have Feedback?" button and the crash
 * report screen reach the maintainer through here.
 */
object Feedback {
    const val ADDRESS = "holographicpengin+InstantJPDict@gmail.com"
    private const val FILE_PROVIDER_SUFFIX = ".protofileprovider"

    fun appVersion(context: Context): String {
        val manager = context.packageManager
        val info = if (Build.VERSION.SDK_INT >= 33) {
            manager.getPackageInfo(context.packageName, android.content.pm.PackageManager.PackageInfoFlags.of(0))
        } else {
            @Suppress("DEPRECATION")
            manager.getPackageInfo(context.packageName, 0)
        }
        return "InstantJPDict ${info.versionName} (${info.longVersionCode})"
    }

    fun deviceInfo(): String =
        "${Build.MANUFACTURER} ${Build.MODEL}, Android ${Build.VERSION.RELEASE} " +
            "(API ${Build.VERSION.SDK_INT})"

    fun feedbackBody(context: Context): String = buildString {
        appendLine("(Describe your feedback or the problem here. Please include any relevant screenshots.)")
        appendLine()
        appendLine(appVersion(context))
        appendLine(deviceInfo())
    }

    fun launch(context: Context, intent: Intent, chooserTitle: String) {
        val mailPackages = context.packageManager.queryIntentActivities(
            Intent(Intent.ACTION_SENDTO, Uri.parse("mailto:")), 0
        ).map { it.activityInfo.packageName }.toSet()
        val emails = context.packageManager.queryIntentActivities(intent, 0)
            .filter { it.activityInfo.packageName in mailPackages }
            .distinctBy { it.activityInfo.packageName }
        when (emails.size) {
            0 -> {
                if (context !is Activity) intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                context.startActivity(intent)
            }
            1 -> {
                val one = intent.forTarget(emails[0])
                if (context !is Activity) one.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                context.startActivity(one)
            }
            else -> AlertDialog.Builder(context)
                .setTitle(chooserTitle)
                .setItems(emails.map { it.loadLabel(context.packageManager).toString() }.toTypedArray()) { _, index ->
                    val chosen = intent.forTarget(emails[index])
                    if (context !is Activity) chosen.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                    context.startActivity(chosen)
                }
                .show()
        }
    }

    private fun Intent.forTarget(info: ResolveInfo): Intent = apply {
        component = ComponentName(info.activityInfo.packageName, info.activityInfo.name)
    }

    fun emailIntent(
        context: Context,
        subject: String,
        body: String,
        attachment: File? = null,
    ): Intent {
        val file = attachment?.takeIf { it.isFile }
        if (file == null) {
            val uri = Uri.parse(
                "mailto:$ADDRESS?subject=${Uri.encode(subject)}&body=${Uri.encode(body)}"
            )
            return Intent(Intent.ACTION_SENDTO, uri)
        }
        return Intent(Intent.ACTION_SEND).apply {
            type = "message/rfc822"
            putExtra(Intent.EXTRA_EMAIL, arrayOf(ADDRESS))
            putExtra(Intent.EXTRA_SUBJECT, subject)
            putExtra(Intent.EXTRA_TEXT, body)
            putExtra(
                Intent.EXTRA_STREAM,
                Uri.Builder()
                    .scheme("content")
                    .authority("${context.packageName}$FILE_PROVIDER_SUFFIX")
                    .appendPath("crashes")
                    .appendPath(file.name)
                    .build()
            )
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
    }
}
