package com.holopengin.instantjpdict

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Bundle
import android.provider.MediaStore
import java.io.File

/** Camera handoff shell: captures through the platform camera intent into the
 * cache directory and forwards the result to ShareImageActivity. */
class ProtoCameraActivity : MainActivity() {
    private var pendingUri: Uri? = null
    private var pendingFile: File? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.CAMERA), 42)
        } else {
            launchCamera()
        }
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == 42 && grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
            launchCamera()
        } else if (requestCode == 42) {
            finish()
        }
    }

    private fun launchCamera() {
        try {
            val dir = File(cacheDir, "proto-camera").apply { mkdirs() }
            val file = File(dir, "capture.jpg")
            pendingFile = file
            val uri = Uri.parse("content://${packageName}.protofileprovider/proto-camera/capture.jpg")
            pendingUri = uri
            val intent = Intent(MediaStore.ACTION_IMAGE_CAPTURE).apply {
                putExtra(MediaStore.EXTRA_OUTPUT, uri)
                addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION or Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            startActivityForResult(intent, 77)
        } catch (_: Throwable) {
            finish()
        }
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != 77) return
        val file = pendingFile
        if (resultCode != RESULT_OK || file == null || !file.exists()) {
            finish()
            return
        }
        val share = Intent(this, ShareImageActivity::class.java).apply {
            action = Intent.ACTION_SEND
            type = "image/jpeg"
            putExtra(Intent.EXTRA_STREAM, pendingUri)
            putExtra(ShareImageActivity.EXTRA_CAMERA_CAPTURE, true)
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
        startActivity(share)
        finish()
    }
}
