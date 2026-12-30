package cat.lux.sample

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import java.io.File

private const val NAME_CHARACTERS = 60

internal class DocumentStore(context: Context) {
    private val resolver = context.contentResolver
    private val root = File(context.cacheDir, "documents")

    fun clear() {
        root.deleteRecursively()
    }

    fun copy(document: Uri): Result<File> {
        val directory = File(root, System.nanoTime().toString())
        return runCatching {
            check(directory.mkdirs())
            val target = File(directory, displayName(document))
            checkNotNull(resolver.openInputStream(document)).use { input ->
                target.outputStream().use { output -> input.copyTo(output) }
            }
            target
        }.onFailure { directory.deleteRecursively() }
    }

    fun discard(copy: File) {
        copy.parentFile?.deleteRecursively()
    }

    private fun displayName(document: Uri): String {
        val name = resolver.query(document, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
            if (cursor.moveToFirst()) cursor.getString(0) else null
        }
        return name?.substringAfterLast('/')?.takeLast(NAME_CHARACTERS)
            ?.takeUnless { it.isBlank() || it == "." || it == ".." }
            ?: "document"
    }
}
