package com.holopengin.instantjpdict

import android.content.ContentProvider
import android.content.ContentValues
import android.database.Cursor
import android.net.Uri
import android.os.ParcelFileDescriptor
import java.io.File

/** Minimal cache-only file provider (mirrors the legacy FileProvider authority). */
class CaptureProvider : ContentProvider() {
    override fun onCreate(): Boolean = true

    override fun openFile(uri: Uri, mode: String): ParcelFileDescriptor {
        val path = uri.lastPathSegment ?: throw java.io.FileNotFoundException(uri.toString())
        val safe = path.replace("..", "")
        val base = context!!.cacheDir
        val candidates = listOf(
            File(base, "proto-camera/$safe"),
            File(base, "bookmarks/$safe"),
            File(base, "crashes/$safe"),
        )
        val file = candidates.firstOrNull { it.exists() } ?: candidates.first()
        val modeBits = if (mode.contains("w")) {
            ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE or ParcelFileDescriptor.MODE_WRITE_ONLY
        } else {
            ParcelFileDescriptor.MODE_READ_ONLY
        }
        file.parentFile?.mkdirs()
        return ParcelFileDescriptor.open(file, modeBits)
    }

    override fun getType(uri: Uri): String = "application/octet-stream"
    override fun query(uri: Uri, projection: Array<out String>?, selection: String?, selectionArgs: Array<out String>?, sortOrder: String?): Cursor? = null
    override fun insert(uri: Uri, values: ContentValues?): Uri? = null
    override fun delete(uri: Uri, selection: String?, selectionArgs: Array<out String>?): Int = 0
    override fun update(uri: Uri, values: ContentValues?, selection: String?, selectionArgs: Array<out String>?): Int = 0
}
