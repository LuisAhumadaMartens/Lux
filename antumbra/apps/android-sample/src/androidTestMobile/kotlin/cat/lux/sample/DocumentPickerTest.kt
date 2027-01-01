package cat.lux.sample

import android.app.Activity
import android.app.Instrumentation.ActivityResult
import android.content.Intent
import android.content.IntentFilter
import android.net.Uri
import android.widget.Button
import androidx.test.core.app.ActivityScenario
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import java.util.UUID
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class DocumentPickerTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val context = instrumentation.targetContext
    private val documents = File(context.cacheDir, "documents")
    private val held = mutableSetOf<Uri>()

    @After
    fun releaseFixtureStreams() {
        held.toList().forEach(::release)
    }

    @Test
    fun overlappingCopiesCannotReplaceTheLatestSelectionOrAttachToIt() {
        launch().use { activity ->
            val initial = document("media", "initial.mp4")
            pick(activity, R.id.open_file_button, initial)
            awaitSource(activity, initial)

            val older = document("media", "older.mp4")
            val olderCopy = startHeldCopy(activity, R.id.open_file_button, older)
            val subtitle = document("subtitles", "stale.vtt")
            val subtitleCopy = startHeldCopy(activity, R.id.add_subtitles_button, subtitle)

            val latest = document("media", "latest.mp4")
            pick(activity, R.id.open_file_button, latest)
            awaitSource(activity, latest)
            activity.onActivity { it.player.pause() }

            release(older)
            release(subtitle)
            await(activity, "the stale copies to be deleted") { !olderCopy.exists() && !subtitleCopy.exists() }
            activity.onActivity {
                assertEquals(latest.lastPathSegment, Uri.parse(it.player.source).lastPathSegment)
                assertTrue(it.player.textTracks.isEmpty())
                assertTrue(it.player.paused)
            }
        }
    }

    @Test
    fun subtitleCopyIsDiscardedWhenItsSourceChanges() {
        launch().use { activity ->
            val media = document("media", "current.mp4")
            pick(activity, R.id.open_file_button, media)
            awaitSource(activity, media)

            val subtitle = document("subtitles", "stale.vtt")
            val subtitleCopy = startHeldCopy(activity, R.id.add_subtitles_button, subtitle)
            activity.onActivity {
                it.player.source = ""
                it.player.pause()
            }

            release(subtitle)
            await(activity, "the stale subtitle copy to be deleted") { !subtitleCopy.exists() }
            activity.onActivity {
                assertTrue(it.player.source.isEmpty())
                assertTrue(it.player.textTracks.isEmpty())
                assertTrue(it.player.paused)
            }
        }
    }

    @Test
    fun recreationCleansOnlyItsOwnImportsAfterTheCopyFinishes() {
        launch().use { first ->
            val retained = document("media", "retained.mp4")
            pick(first, R.id.open_file_button, retained)
            awaitSource(first, retained)
            val retainedCopy = requireNotNull(cachedCopy(retained))

            launch(Intent.FLAG_ACTIVITY_MULTIPLE_TASK).use { second ->
                val pending = document("media", "pending.mp4")
                val pendingCopy = startHeldCopy(second, R.id.open_file_button, pending)
                val destroyedCache = pendingCopy.parentFile?.parentFile ?: error("Missing activity cache")
                assertTrue(retainedCopy.exists())

                second.recreate()
                assertTrue(retainedCopy.exists())
                release(pending)
                await(second, "the destroyed activity's cache to be removed") { !destroyedCache.exists() }
                second.onActivity { assertTrue(it.player.source.isEmpty()) }

                val replacement = document("media", "replacement.mp4")
                pick(second, R.id.open_file_button, replacement)
                awaitSource(second, replacement)
                assertTrue(retainedCopy.exists())
            }

            assertTrue(retainedCopy.exists())
        }
    }

    @Test
    fun recreationDeliversAPendingMediaPickerResultToTheNewActivity() {
        launch().use { activity ->
            val pending = document("media", "after-recreation.mp4")
            pick(activity, R.id.open_file_button, null)
            activity.recreate()
            activity.onActivity { sample ->
                assertTrue(sample.player.source.isEmpty())
                sample.importPickedMedia(pending)
            }
            awaitSource(activity, pending)
        }
    }

    @Test
    fun failedSubtitleAttachmentReleasesItsCopy() {
        launch().use { activity ->
            val media = document("media", "watch.mp4")
            pick(activity, R.id.open_file_button, media)
            awaitSource(activity, media)

            val good = document("subtitles", "captions.vtt")
            pick(activity, R.id.add_subtitles_button, good)
            await(activity, "a cue from the picked subtitle") { sample ->
                sample.player.textTracks.any { it.label == good.lastPathSegment && sample.player.cues(it.index).isNotEmpty() }
            }

            val bad = document("invalid", "invalid.vtt")
            val failedCopy = startHeldCopy(activity, R.id.add_subtitles_button, bad)
            release(bad)
            await(activity, "the failed subtitle copy to be deleted") { !failedCopy.exists() }

            activity.onActivity { sample ->
                assertFalse(sample.player.textTracks.any { it.label == bad.lastPathSegment })
            }
        }
    }

    private fun launch(flags: Int = 0): ActivityScenario<MainActivity> = ActivityScenario.launch(
        Intent(context, MainActivity::class.java)
            .setData(Uri.parse("lux-test:${UUID.randomUUID()}"))
            .addFlags(flags),
    )

    private fun document(kind: String, name: String): Uri = Uri.Builder()
        .scheme("content")
        .authority(PickerDocumentProvider.AUTHORITY)
        .appendPath(kind)
        .appendPath("${UUID.randomUUID()}-$name")
        .build()

    private fun startHeldCopy(activity: ActivityScenario<MainActivity>, button: Int, uri: Uri): File {
        context.contentResolver.call(uri, "hold", uri.toString(), null)
        held += uri
        pick(activity, button, uri)
        val opened = context.contentResolver.call(uri, "await-open", uri.toString(), null)?.getBoolean("opened")
        assertEquals("Picker did not open $uri", true, opened)
        await(activity, "the in-progress copy of $uri") { cachedCopy(uri) != null }
        return requireNotNull(cachedCopy(uri))
    }

    private fun release(uri: Uri) {
        context.contentResolver.call(uri, "release", uri.toString(), null)
        held -= uri
    }

    private fun pick(activity: ActivityScenario<MainActivity>, button: Int, uri: Uri?) {
        val filter = IntentFilter(Intent.ACTION_OPEN_DOCUMENT).apply {
            addDataType("*/*")
            addCategory(Intent.CATEGORY_OPENABLE)
        }
        val result = uri?.let { ActivityResult(Activity.RESULT_OK, Intent().setData(it)) }
        val monitor = instrumentation.addMonitor(filter, result, true)
        try {
            activity.onActivity { assertTrue(it.findViewById<Button>(button).performClick()) }
            assertEquals("The button must launch the document picker", 1, monitor.hits)
        } finally {
            instrumentation.removeMonitor(monitor)
        }
    }

    private fun cachedCopy(uri: Uri): File? =
        documents.walkTopDown().firstOrNull { it.isFile && it.name == uri.lastPathSegment }

    private fun awaitSource(activity: ActivityScenario<MainActivity>, uri: Uri) {
        await(activity, "the selected media $uri") {
            Uri.parse(it.player.source).lastPathSegment == uri.lastPathSegment && it.player.duration.isFinite()
        }
    }

    private fun await(activity: ActivityScenario<MainActivity>, description: String, condition: (MainActivity) -> Boolean) {
        val reached = CountDownLatch(1)
        val done = AtomicBoolean()
        activity.onActivity { sample ->
            val view = sample.window.decorView
            val check = object : Runnable {
                override fun run() {
                    if (done.get()) return
                    if (condition(sample)) reached.countDown() else view.postOnAnimation(this)
                }
            }
            check.run()
        }
        try {
            assertTrue(
                "Timed out waiting for $description",
                reached.await(PickerDocumentProvider.TIMEOUT_SECONDS, TimeUnit.SECONDS),
            )
        } finally {
            done.set(true)
        }
    }
}
