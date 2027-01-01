package cat.lux.core

import android.os.SystemClock
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxAssCuePlacement
import cat.lux.LuxStatus
import cat.lux.LuxStyledCueFlag
import cat.lux.LuxStyledRunFlag
import cat.lux.LuxTextEmphasisPosition
import cat.lux.LuxTextEmphasisStyle
import cat.lux.LuxTextEmphasisSymbol
import cat.lux.LuxTextTrackKind
import cat.lux.LuxTextTrackMode
import cat.lux.testing.LuxMediaServer
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.collect
import kotlinx.coroutines.launch
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxMediaBindingsTest {
    private fun <T> onMain(block: () -> T): T {
        var outcome: Result<T>? = null
        InstrumentationRegistry.getInstrumentation().runOnMainSync { outcome = runCatching(block) }
        return outcome!!.getOrThrow()
    }

    private fun withPlayer(block: (LuxPlayer) -> Unit) {
        onMain { LuxPlayer().use(block) }
    }

    private fun expectStatus(status: LuxStatus, block: () -> Unit) {
        try {
            block()
        } catch (exception: LuxException) {
            assertEquals(status, exception.status)
            return
        }
        fail("Expected LuxException with $status")
    }

    @Test
    fun aPlayerWithoutASourceHasNoTracksOrBreaks() {
        withPlayer { player: LuxPlayer ->
            assertTrue(player.audioTracks.isEmpty())
            assertTrue(player.videoTracks.isEmpty())
            assertTrue(player.textTracks.isEmpty())
            assertFalse(player.selectAudioTrack("missing"))
            assertFalse(player.selectVideoTrack("missing"))
            assertFalse(player.clearVideoTrackSelection())
            assertTrue(player.adBreaks.isEmpty())
            assertNull(player.currentAdBreak)
            assertTrue(player.currentAdBreakTime.isNaN())
            assertFalse(player.canSkipAdBreak)
            assertFalse(player.skipAdBreak())
        }
    }

    @Test
    fun textTracksAndStyledCuesRoundTrip() {
        withPlayer { player: LuxPlayer ->
            val index = player.addTextTrack(LuxTextTrackKind.Captions, "Français", "fr")
            val track: LuxTextTrack = player.textTracks[index]
            assertTrue(track.id.isNotEmpty())
            assertEquals(LuxTextTrackKind.Captions, track.kind)
            assertEquals("Français", track.label)
            assertEquals("fr", track.language)
            player.setTextTrackMode(index, LuxTextTrackMode.Showing)
            val showing: LuxTextTrack = player.textTracks[index]
            assertEquals(LuxTextTrackMode.Showing, showing.mode)
            assertEquals(track.id, showing.id)
            assertEquals(player.textTracks, player.tracks.value.text)
            val extra = player.addTextTrack(LuxTextTrackKind.Subtitles)
            player.removeTextTrack(extra)
            assertEquals(listOf(track.id), player.textTracks.map { it.id })

            val cue =
                LuxTextCue(
                    startTime = 0.0,
                    endTime = 5.0,
                    runs =
                        listOf(
                            LuxTextRun(
                                text = "Héllo 😀",
                                voice = "Ada",
                                language = "en-GB",
                                classes = listOf("loud", "far"),
                                flags = setOf(LuxStyledRunFlag.Bold, LuxStyledRunFlag.HasForegroundColor),
                                foregroundArgb = 0x80FF0000.toInt(),
                            ),
                            LuxTextRun(
                                text = " world",
                                flags = setOf(LuxStyledRunFlag.HasEmphasisColor),
                                emphasisStyle = LuxTextEmphasisStyle.Filled,
                                emphasisSymbol = LuxTextEmphasisSymbol.Dot,
                                emphasisPosition = LuxTextEmphasisPosition.Before,
                                emphasisArgb = 0x80123456.toInt(),
                            ),
                        ),
                    flags = setOf(LuxStyledCueFlag.SnapToLines),
                    line = 2.0,
                    position = 25.0,
                    size = 60.0,
                    alignment = "start",
                    assPlacement = LuxAssCuePlacement.NotAss,
                    shearPercent = 16.78842,
                )
            val id = player.addCue(index, cue)
            assertNotNull(id)

            assertEquals(cue.copy(id = id), player.cues(index).single())
            val active = player.activeCues(index).single()
            assertEquals(id, active.id)
            assertEquals("Héllo 😀 world", active.text)
            assertEquals(5.0, active.endTime, 0.0)

            player.removeCue(index, id!!)
            assertTrue(player.cues(index).isEmpty())
            assertNotNull(player.addBitmapCue(index, LuxBitmapCue(6.0, 7.0, 2, 1, ByteArray(8))))
            expectStatus(LuxStatus.InvalidArgument) {
                player.addBitmapCue(index, LuxBitmapCue(6.0, 7.0, 2, 2, ByteArray(8)))
            }
            expectStatus(LuxStatus.InvalidArgument) { player.cues(index + 1) }
        }
    }

    @Test
    fun aTextTrackFromAUrlIsFetchedThroughThePort() {
        val subtitles = "WEBVTT\n\n00:00.000 --> 00:05.000\nHello\n".toByteArray()
        LuxMediaServer(mapOf("/subtitles.vtt" to subtitles)).use { server ->
            val player: LuxPlayer = onMain { LuxPlayer() }
            try {
                val url = server.url("/subtitles.vtt")
                val index = onMain { player.addTextTrackFromUrl(LuxTextTrackKind.Subtitles, url) }
                val deadline = SystemClock.elapsedRealtime() + TIMEOUT_MILLIS
                while (onMain { player.cues(index).isEmpty() } && SystemClock.elapsedRealtime() < deadline) {
                    SystemClock.sleep(POLL_MILLIS)
                }
                assertEquals("Hello", onMain { player.cues(index).single().runs.single().text })
            } finally {
                onMain { player.close() }
            }
        }
    }

    @Test
    fun adBreaksOfEveryKindCrossTheBoundary() {
        withPlayer { player: LuxPlayer ->
            assertTrue(player.setClientSideAdBreaks(listOf(LuxClientSideAdBreak("mid", 10.0))))
            assertTrue(player.reportClientSideAdBreak("mid", 10.0))
            assertEquals("mid", player.currentAdBreak?.id)
            player.endClientSideAdBreak()
            assertTrue(player.setClientSideAdBreaks(emptyList()))

            val stitched = LuxStitchedAdBreak("pré", 10.0, 5.0, skipControlOffset = 2.0, restrictSkip = true)
            assertTrue(player.setStitchedAdBreaks(listOf(stitched)))
            val found = player.adBreaks.single()
            assertEquals("pré", found.id)
            assertEquals(10.0, found.start, 0.0)
            assertEquals(15.0, found.end, 0.0)
            assertEquals(2.0, found.skipControlOffset!!, 0.0)
            assertNull(found.skipControlDuration)
            assertTrue(found.restrictSkip)
            assertFalse(found.restrictJump)
            assertTrue(player.setStitchedAdBreaks(emptyList()))

            assertTrue(player.setServerGuidedAdBreaks(listOf(LuxServerGuidedAdBreak("guided", 20.0, 4.0))))
            assertEquals("guided", player.adBreaks.single().id)
        }
    }

    @Test
    fun theFirstCaptionFrameIsReportedOnce() {
        withPlayer { player: LuxPlayer ->
            val frame = player.takeCaptionFrame()
            assertNotNull(frame)
            assertEquals(0, frame!!.cueCount)
            assertTrue(frame.json.startsWith("{"))
            assertNull(player.takeCaptionFrame())
        }
    }

    private class ShiftedMapping(private val offset: Double) : LuxAdTimeMapping {
        var streamTimeCalls = 0
        var failing = false

        override fun hasMapping(): Boolean = true

        override fun contentTimeForStreamTime(streamTime: Double): Double {
            check(!failing) { "content time is unavailable" }
            return streamTime + offset
        }

        override fun streamTimeForContentTime(contentTime: Double): Double {
            check(!failing) { "stream time is unavailable" }
            streamTimeCalls += 1
            return contentTime - offset
        }

        override fun previousBreakForStreamTime(streamTime: Double): LuxAdBreak? =
            LuxAdBreak("mid-roll \uD83D\uDCFA", 1.0, 2.0, 101.0, 101.0, null, null, false, false)
    }

    @Test
    fun anAdTimeMappingConvertsBetweenStreamAndContentTime() {
        withPlayer { player: LuxPlayer ->
            val references = LuxNative.diagnostics()[1]
            val mapping = ShiftedMapping(100.0)

            assertTrue(player.setAdTimeMapping(mapping))

            assertEquals(references + 1, LuxNative.diagnostics()[1])
            assertEquals(100.0, player.contentTime, 0.0)
            assertTrue(player.seekToContentTime(130.0))
            assertTrue(mapping.streamTimeCalls > 0)
            assertEquals(1.0, player.currentTime, 0.0)
            assertEquals(101.0, player.contentTime, 0.0)

            assertTrue(player.setAdTimeMapping(ShiftedMapping(5.0)))
            assertEquals(references + 1, LuxNative.diagnostics()[1])
            assertEquals(6.0, player.contentTime, 0.0)

            assertTrue(player.setAdTimeMapping(null))
            assertEquals(references, LuxNative.diagnostics()[1])
            assertEquals(player.currentTime, player.contentTime, 0.0)
        }
    }

    @Test
    fun aThrowingAdTimeMappingDoesNotUnwindIntoThePlayer() {
        withPlayer { player ->
            val mapping = ShiftedMapping(100.0)
            assertTrue(player.setAdTimeMapping(mapping))
            mapping.failing = true

            assertTrue(player.contentTime.isNaN())
            assertFalse(player.seekToContentTime(130.0))

            mapping.failing = false
            assertEquals(100.0, player.contentTime, 0.0)
        }
    }

    @Test
    fun closingAPlayerReleasesItsAdTimeMapping() {
        var outcome: Result<Unit>? = null
        InstrumentationRegistry.getInstrumentation().runOnMainSync {
            outcome =
                runCatching {
                    val before = LuxNative.diagnostics()
                    repeat(MAPPED_PLAYERS) {
                        LuxPlayer().use { player -> player.setAdTimeMapping(ShiftedMapping(1.0)) }
                    }
                    assertArrayEquals(before, LuxNative.diagnostics())
                }
        }
        outcome!!.getOrThrow()
    }

    @Test
    fun restrictionAndMetadataFlowsStartAndStopNatively() {
        val scope = CoroutineScope(Dispatchers.Main.immediate)
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        lateinit var player: LuxPlayer
        var failure: Throwable? = null
        instrumentation.runOnMainSync {
            player = LuxPlayer()
            scope.launch { runCatching { player.adRestrictions.collect() }.onFailure { failure = it } }
            scope.launch { runCatching { player.timedMetadata.collect() }.onFailure { failure = it } }
        }
        Thread.sleep(PUMP_WAIT_MILLIS)
        instrumentation.runOnMainSync { player.close() }
        instrumentation.waitForIdleSync()
        scope.cancel()
        assertNull(failure)
    }

    private companion object {
        private const val PUMP_WAIT_MILLIS = 200L
        private const val MAPPED_PLAYERS = 50
        private const val TIMEOUT_MILLIS = 10_000L
        private const val POLL_MILLIS = 50L
    }
}
