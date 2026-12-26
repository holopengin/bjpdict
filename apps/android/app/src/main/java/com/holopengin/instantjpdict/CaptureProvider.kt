package com.holopengin.instantjpdict

import android.content.ContentProvider
import android.content.ContentValues
import android.database.Cursor
import android.net.Uri
import android.os.ParcelFileDescriptor
import java.io.File
import java.io.FileNotFoundException

/** Minimal cache-only file provider (mirrors the legacy FileProvider authority). */
class CaptureProvider : ContentProvider() {
    override fun onCreate(): Boolean = true

    private fun resolve(uri: Uri): File {
        val ctx = context ?: throw FileNotFoundException(uri.toString())
        val segments = uri.pathSegments
        if (segments.size != 2) throw FileNotFoundException(uri.toString())
        val dirName = segments[0]
        val name = segments[1]
        if (dirName !in ALLOWED_DIRS ||
            name.isEmpty() ||
            name == "." ||
            name == ".." ||
            name.contains('/') ||
            name.contains('\\') ||
            name.contains('\u0000')
        ) {
            throw FileNotFoundException(uri.toString())
        }
        val base = File(ctx.cacheDir, dirName)
        val file = File(base, name)
        val basePath = base.canonicalFile.path + File.separator
        if (!file.canonicalFile.path.startsWith(basePath)) {
            throw FileNotFoundException(uri.toString())
        }
        return file
    }

    override fun openFile(uri: Uri, mode: String): ParcelFileDescriptor {
        val file = resolve(uri)
        val modeBits = if (mode.contains("w")) {
            ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE or ParcelFileDescriptor.MODE_WRITE_ONLY
        } else {
            ParcelFileDescriptor.MODE_READ_ONLY
        }
        file.parentFile?.mkdirs()
        return ParcelFileDescriptor.open(file, modeBits)
    }

    override fun getType(uri: Uri): String {
        val name = try {
            resolve(uri).name
        } catch (_: FileNotFoundException) {
            return "application/octet-stream"
        }
        return when (name.substringAfterLast('.', "").lowercase()) {
            "png" -> "image/png"
            "jpg", "jpeg" -> "image/jpeg"
            "webp" -> "image/webp"
            "txt", "log" -> "text/plain"
            "csv" -> "text/csv"
            "zip" -> "application/zip"
            else -> "application/octet-stream"
        }
    }

    override fun query(uri: Uri, projection: Array<out String>?, selection: String?, selectionArgs: Array<out String>?, sortOrder: String?): Cursor? = null
    override fun insert(uri: Uri, values: ContentValues?): Uri? = null
    override fun delete(uri: Uri, selection: String?, selectionArgs: Array<out String>?): Int = 0
    override fun update(uri: Uri, values: ContentValues?, selection: String?, selectionArgs: Array<out String>?): Int = 0

    private companion object {
        val ALLOWED_DIRS = setOf("proto-camera", "bookmarks", "crashes")
    }
}
