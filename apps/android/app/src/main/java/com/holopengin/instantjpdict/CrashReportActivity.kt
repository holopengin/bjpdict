package com.holopengin.instantjpdict

import android.app.Activity
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.os.Bundle
import android.view.Gravity
import android.view.ViewGroup
import android.widget.Button
import android.widget.CheckBox
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import java.io.File

/** Native, AndroidX-free crash screen: shows the report and offers to email it. */
class CrashReportActivity : Activity() {
    private var crashFile: File? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        crashFile = intent.getStringExtra(EXTRA_CRASH_FILE)?.let { File(it) }?.takeIf { it.isFile }
        val trace = try {
            crashFile?.readText()
        } catch (_: Exception) {
            null
        } ?: "No crash log was found."
        val pad = (20 * resources.displayMetrics.density).toInt()

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(pad, pad, pad, pad)
            setBackgroundColor(Color.WHITE)
        }
        val header = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, 0, 0, pad / 2)
        }
        header.addView(Button(this).apply {
            text = "←"
            contentDescription = "Back"
            setOnClickListener { finish() }
        })
        header.addView(TextView(this).apply {
            text = "Crash report"
            textSize = 22f
            setTextColor(Color.BLACK)
            setPadding(pad / 2, 0, 0, 0)
        })
        root.addView(header, LinearLayout.LayoutParams(MATCH, WRAP))

        fun paragraph(text: String, size: Float = 15f, color: Int = Color.BLACK): TextView =
            TextView(this).apply {
                this.text = text
                textSize = size
                setTextColor(color)
                setLineSpacing(0f, 1.15f)
            }

        root.addView(paragraph(
            "InstantJPDict closed unexpectedly. The details below help fix it — send them to the developer?",
            16f,
        ), LinearLayout.LayoutParams(MATCH, WRAP))
        val attach = CheckBox(this).apply { text = "Attach crash log"; isChecked = true }
        root.addView(attach, LinearLayout.LayoutParams(MATCH, WRAP))

        val actions = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        actions.addView(Button(this).apply {
            text = "Email crash report"
            isAllCaps = false
            setOnClickListener { sendReport(attach.isChecked) }
        }, LinearLayout.LayoutParams(0, WRAP, 1f))
        actions.addView(Button(this).apply {
            text = "Close"
            isAllCaps = false
            setOnClickListener { finish() }
        }, LinearLayout.LayoutParams(WRAP, WRAP))
        root.addView(actions, LinearLayout.LayoutParams(MATCH, WRAP))
        root.addView(paragraph("Crash log", 14f, Color.DKGRAY), LinearLayout.LayoutParams(MATCH, WRAP))
        val traceView = TextView(this).apply {
            text = trace
            textSize = 12f
            typeface = Typeface.MONOSPACE
            setTextColor(Color.DKGRAY)
            setTextIsSelectable(true)
        }
        val scroll = ScrollView(this)
        scroll.addView(traceView, ViewGroup.LayoutParams(MATCH, WRAP))
        root.addView(scroll, LinearLayout.LayoutParams(MATCH, 0, 1f))
        setContentView(root)
    }

    private fun sendReport(includeAttachment: Boolean) {
        val body = buildString {
            appendLine("InstantJPDict crash report")
            appendLine(Feedback.appVersion(this@CrashReportActivity))
            appendLine(Feedback.deviceInfo())
            appendLine()
            appendLine("What were you doing when it crashed?")
            if (includeAttachment && crashFile != null) {
                appendLine()
                appendLine("(The crash log is attached.)")
            }
        }
        val attachment = crashFile?.takeIf { includeAttachment }
        try {
            Feedback.launch(
                this,
                Feedback.emailIntent(
                    this,
                    subject = "InstantJPDict crash report",
                    body = body,
                    attachment = attachment,
                ),
                chooserTitle = "Email crash report",
            )
        } catch (_: ActivityNotFoundException) {
            Toast.makeText(this, "No email app found to send the report", Toast.LENGTH_LONG).show()
        } catch (_: Exception) {
            Toast.makeText(this, "No email app found to send the report", Toast.LENGTH_LONG).show()
        }
    }

    companion object {
        private const val EXTRA_CRASH_FILE = "crash_file"
        private const val MATCH = ViewGroup.LayoutParams.MATCH_PARENT
        private const val WRAP = ViewGroup.LayoutParams.WRAP_CONTENT

        fun intent(context: Context, crashFile: File): Intent =
            Intent(context, CrashReportActivity::class.java)
                .putExtra(EXTRA_CRASH_FILE, crashFile.absolutePath)
    }
}
