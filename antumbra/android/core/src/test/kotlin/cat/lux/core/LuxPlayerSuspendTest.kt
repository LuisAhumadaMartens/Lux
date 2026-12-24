package cat.lux.core

import cat.lux.LuxEventType
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.async
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

@OptIn(ExperimentalCoroutinesApi::class)
class LuxPlayerSuspendTest {
    private val fixture = Fixture()
    private val bindings = fixture.bindings
    private val player = fixture.player

    private fun emitAndDrain(type: LuxEventType) {
        bindings.emit(type)
        player.drain()
    }

    @Test
    fun prepareReturnsOnceTheMetadataIsLoaded() =
        runTest {
            val outcome = async(eager()) { runCatching { player.prepare("https://example.test/a.mp4") } }
            player.drain()
            assertFalse(outcome.isCompleted)

            emitAndDrain(LuxEventType.LoadedMetadata)

            assertTrue(outcome.await().isSuccess)
            assertEquals(listOf("setSource", "load"), bindings.calls)
        }

    @Test
    fun prepareIgnoresEventsThatTheNewLoadDropped() =
        runTest {
            bindings.emit(LuxEventType.LoadedMetadata)

            val outcome = async(eager()) { runCatching { player.prepare("https://example.test/b.mp4") } }
            player.drain()

            assertFalse(outcome.isCompleted)
            outcome.cancel()
        }

    @Test
    fun prepareFailsWithThePlayerError() =
        runTest {
            val outcome = async(eager()) { runCatching { player.prepare("https://example.test/a.mp4") } }
            bindings.errorCode = 1234
            bindings.errorMessage = "no decoder"

            emitAndDrain(LuxEventType.Error)

            val failure = outcome.await().exceptionOrNull() as LuxPlaybackException
            assertEquals(1234, failure.error?.rawCode)
            assertEquals("no decoder", failure.error?.message)
        }

    @Test
    fun aNewLoadCancelsThePendingPrepare() =
        runTest {
            val first = async(eager()) { runCatching { player.prepare("https://example.test/a.mp4") } }

            player.source = "https://example.test/b.mp4"

            assertTrue(first.await().exceptionOrNull() is CancellationException)
        }

    @Test
    fun aSecondPrepareReplacesTheFirst() =
        runTest {
            val first = async(eager()) { runCatching { player.prepare("https://example.test/a.mp4") } }
            val second = async(eager()) { runCatching { player.prepare("https://example.test/b.mp4") } }

            emitAndDrain(LuxEventType.LoadedMetadata)

            assertTrue(first.await().exceptionOrNull() is CancellationException)
            assertTrue(second.await().isSuccess)
        }

    @Test
    fun aPrepareStartedWhileAnEventIsDeliveredKeepsWaiting() =
        runTest {
            val first = async(eager()) { runCatching { player.prepare("https://example.test/a.mp4") } }
            player.drain()
            val second =
                async(eager()) {
                    player.playbackState.first { it.readyState == 1 }
                    runCatching { player.prepare("https://example.test/b.mp4") }
                }

            bindings.readyState = 1
            emitAndDrain(LuxEventType.LoadedMetadata)

            assertTrue(first.await().exceptionOrNull() is CancellationException)
            assertFalse(second.isCompleted)
            second.cancel()
        }

    @Test
    fun closingCancelsPendingCalls() =
        runTest {
            val preparing = async(eager()) { runCatching { player.prepare("https://example.test/a.mp4") } }
            val playing = async(eager()) { runCatching { player.awaitPlay() } }

            player.close()

            assertTrue(preparing.await().exceptionOrNull() is CancellationException)
            assertTrue(playing.await().exceptionOrNull() is CancellationException)
        }

    @Test
    fun aCancelledCallerLeavesThePlayerUsable() =
        runTest {
            val abandoned = async(eager()) { player.prepare("https://example.test/a.mp4") }
            abandoned.cancel()

            emitAndDrain(LuxEventType.LoadedMetadata)

            assertTrue(abandoned.isCancelled)
            assertFalse(player.isClosed)
        }

    @Test
    fun prepareRejectsAnEmptySourceAndAClosedPlayer() =
        runTest {
            assertTrue(runCatching { player.prepare("") }.exceptionOrNull() is IllegalArgumentException)
            player.close()
            assertTrue(
                runCatching { player.prepare("https://example.test/a.mp4") }.exceptionOrNull()
                    is IllegalStateException,
            )
        }

    @Test
    fun awaitPlayReturnsWhenPlaybackIsAllowed() =
        runTest {
            val outcome = async(eager()) { runCatching { player.awaitPlay() } }
            bindings.resolvePlay(bindings.lastPlayRequest, LuxPlayResult.Ok)

            player.drain()

            assertTrue(outcome.await().isSuccess)
        }

    @Test
    fun awaitPlayThrowsTheRejection() =
        runTest {
            val outcome = async(eager()) { runCatching { player.awaitPlay() } }
            bindings.resolvePlay(bindings.lastPlayRequest, LuxPlayResult.NotAllowed)

            player.drain()

            val failure = outcome.await().exceptionOrNull() as LuxPlayException
            assertEquals(LuxPlayResult.NotAllowed, failure.result)
        }

    @Test
    fun playKeepsTheRequestIdsOfAwaitPlayToItself() {
        val reserved = 1L shl 62

        assertTrue(runCatching { player.play(reserved) }.exceptionOrNull() is IllegalArgumentException)
        player.play(reserved - 1)

        assertEquals(reserved - 1, bindings.lastPlayRequest)
        assertEquals(listOf("play"), bindings.calls)
    }

    @Test
    fun awaitPlayIgnoresTheResultsOfOtherRequests() =
        runTest {
            val outcome = async(eager()) { runCatching { player.awaitPlay() } }
            bindings.resolvePlay(7, LuxPlayResult.Abort)

            player.drain()

            assertFalse(outcome.isCompleted)
            outcome.cancel()
        }
}
