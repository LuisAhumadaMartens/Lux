package cat.lux.core

import cat.lux.ErrorCode
import cat.lux.LuxEventType
import cat.lux.LuxTextTrackKind
import cat.lux.LuxTextTrackMode
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

@OptIn(ExperimentalCoroutinesApi::class)
class LuxPlayerFlowTest {
    private val fixture = Fixture()
    private val bindings = fixture.bindings
    private val player = fixture.player

    @Test
    fun theStateStartsWithThePlayerValues() {
        val state = player.playbackState.value
        assertTrue(state.paused)
        assertEquals(1.0, state.volume, 0.0)
        assertEquals("", state.source)
        assertNull(state.error)
        assertTrue(player.timeline.value.duration.isNaN())
    }

    @Test
    fun changesMadeThroughThePlayerShowAtOnce() {
        player.volume = 0.25
        player.muted = true
        player.playbackRate = 2.0
        player.source = "https://example.test/a.mp4"
        player.play()
        player.currentTime = 4.0

        val state = player.playbackState.value
        assertEquals(0.25, state.volume, 0.0)
        assertTrue(state.muted)
        assertEquals(2.0, state.playbackRate, 0.0)
        assertEquals("https://example.test/a.mp4", state.source)
        assertEquals(false, state.paused)
        assertEquals(4.0, player.timeline.value.currentTime, 0.0)
    }

    @Test
    fun theStateIsCurrentWhenAnEventArrives() =
        runTest {
            val seen = mutableListOf<Pair<Double, List<LuxTimeRange>>>()
            backgroundScope.launch(eager()) {
                player.events.collect {
                    seen.add(player.timeline.value.duration to player.timeline.value.buffered)
                }
            }
            bindings.duration = 12.0
            bindings.buffered = listOf(LuxTimeRange(0.0, 3.0))
            bindings.emit(LuxEventType.Progress)

            player.drain()

            assertEquals(listOf(12.0 to listOf(LuxTimeRange(0.0, 3.0))), seen)
        }

    @Test
    fun anErrorReachesTheStateAndTheEvents() =
        runTest {
            val received = mutableListOf<LuxQueueEntry.Event>()
            backgroundScope.launch(eager()) { player.events.collect { received.add(it) } }
            bindings.errorCode = LuxMediaErrorCode.SourceNotSupported.value
            bindings.errorMessage = "LUX-4001: broken"
            bindings.emit(LuxEventType.Error, detail = "why", error = 4)

            player.drain()

            assertEquals(LuxEventType.Error, received.single().event.type)
            assertEquals("why", received.single().detail)
            assertEquals("LUX-4001: broken", player.playbackState.value.error?.message)
            assertEquals(LuxMediaErrorCode.SourceNotSupported, player.playbackState.value.error?.code)
            assertEquals(ErrorCode.CodecUnsupported, player.playbackState.value.error?.detail)
        }

    @Test
    fun aSlowCollectorLosesNoEvents() =
        runTest {
            val received = mutableListOf<ULong>()
            backgroundScope.launch(eager()) {
                player.events.collect {
                    kotlinx.coroutines.delay(1)
                    received.add(it.event.sequence)
                }
            }
            repeat(500) { bindings.emit(LuxEventType.TimeUpdate) }

            player.drain()
            testScheduler.advanceTimeBy(1_000)
            testScheduler.runCurrent()

            assertEquals((1..500).map { it.toULong() }, received)
        }

    @Test
    fun theListenerAndTheFlowBothSeeEveryEvent() =
        runTest {
            val listened = mutableListOf<LuxQueueEntry>()
            player.listener = LuxPlayerListener { listened.add(it) }
            bindings.emit(LuxEventType.Play)

            player.drain()

            assertEquals(1, listened.size)
        }

    @Test
    fun aCollectorMayCloseThePlayer() =
        runTest {
            backgroundScope.launch(eager()) {
                player.playbackState.first { it.muted }
                player.close()
            }

            player.muted = true

            assertTrue(player.isClosed)
            assertEquals(1, bindings.destroyed)
        }

    @Test
    fun theTracksAreCurrentWhenATrackEventArrives() =
        runTest {
            val seen = mutableListOf<List<String>>()
            backgroundScope.launch(eager()) {
                player.events.collect { seen.add(player.tracks.value.audio.map { it.id }) }
            }
            bindings.media.audio = listOf(audioTrackNamed("a1"))
            bindings.emit(LuxEventType.AudioTrackAdd)

            player.drain()

            assertEquals(listOf(listOf("a1")), seen)
        }

    @Test
    fun otherEventsDoNotReadTheTracksAgain() {
        bindings.media.audio = listOf(audioTrackNamed("a1"))
        bindings.emit(LuxEventType.TimeUpdate)

        player.drain()

        assertTrue(player.tracks.value.audio.isEmpty())
    }

    @Test
    fun aNewSourceDropsTheOldTracksAtOnce() {
        bindings.media.audio = listOf(audioTrackNamed("a1"))
        bindings.emit(LuxEventType.LoadedMetadata)
        player.drain()
        assertEquals(1, player.tracks.value.audio.size)

        bindings.media.audio = emptyList()
        player.source = "https://example.test/b.mp4"

        assertTrue(player.tracks.value.audio.isEmpty())
    }

    @Test
    fun textTrackCallsShowInTheTracksAtOnce() {
        val index = player.addTextTrack(LuxTextTrackKind.Captions, "Fran\u00e7ais", "fr")

        assertEquals("fr", player.tracks.value.text.single().language)
        assertEquals(LuxTextTrackMode.Disabled, player.tracks.value.text.single().mode)

        player.setTextTrackMode(index, LuxTextTrackMode.Showing)

        assertEquals(LuxTextTrackMode.Showing, player.tracks.value.text.single().mode)

        player.removeTextTrack(index)

        assertTrue(player.tracks.value.text.isEmpty())
    }

    private fun audioTrackNamed(id: String) = FakeAudioTrack(intArrayOf(0, 1, id.length, 0, 0), id)

    @Test
    fun theLastStateSurvivesClose() {
        player.volume = 0.5
        player.close()

        assertEquals(0.5, player.playbackState.value.volume, 0.0)
    }
}
