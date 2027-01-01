package cat.lux.sample

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import java.io.File
import java.nio.file.Files

private const val NAME_CHARACTERS = 60

internal class DocumentStore(context: Context) {
    private val resolver = context.contentResolver
    private val base = File(context.cacheDir, "documents")
    private var root: File? = null
    private var copiesInProgress = 0
    private var closed = false

    @Synchronized
    fun close() {
        closed = true
        cleanClosedStore()
    }

    fun copy(document: Uri): Result<File> = runCatching {
        val directory = beginCopy()
        try {
            val target = File(directory, displayName(document))
            checkNotNull(resolver.openInputStream(document)).use { input ->
                target.outputStream().use { output -> input.copyTo(output) }
            }
            target
        } catch (error: Exception) {
            directory.deleteRecursively()
            throw error
        } finally {
            endCopy()
        }
    }

    @Synchronized
    private fun beginCopy(): File {
        check(!closed)
        val activityRoot = root ?: run {
            Files.createDirectories(base.toPath())
            Files.createTempDirectory(base.toPath(), "activity-").toFile().also { root = it }
        }
        return Files.createTempDirectory(activityRoot.toPath(), "copy-").toFile().also { copiesInProgress++ }
    }

    @Synchronized
    private fun endCopy() {
        copiesInProgress--
        cleanClosedStore()
    }

    private fun cleanClosedStore() {
        if (closed && copiesInProgress == 0) {
            root?.deleteRecursively()
            root = null
        }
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
