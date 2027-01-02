package cat.lux.core

import android.graphics.ImageFormat
import android.media.ImageReader
import android.media.MediaCodecList
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.Uri
import android.os.Handler
import android.os.HandlerThread
import android.os.ParcelFileDescriptor
import android.os.SystemClock
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxEvent
import cat.lux.LuxEventType
import cat.lux.LuxTextTrackKind
import cat.lux.LuxTextTrackMode
import cat.lux.testing.LuxMediaServer
import java.io.File
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Assume.assumeTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxPlayerPlaybackTest {
    private fun <T> onMain(block: () -> T): T {
        var outcome: Result<T>? = null
        InstrumentationRegistry.getInstrumentation().runOnMainSync { outcome = runCatching(block) }
        return outcome!!.getOrThrow()
    }

    private fun asset(name: String): ByteArray =
        InstrumentationRegistry.getInstrumentation().context.assets.open(name).use { it.readBytes() }

    private fun awaitOnMain(player: LuxPlayer, what: String, condition: (LuxPlayer) -> Boolean) {
        val deadline = SystemClock.elapsedRealtime() + TIMEOUT_MILLIS
        while (SystemClock.elapsedRealtime() < deadline) {
            if (onMain { condition(player) }) {
                return
            }
            SystemClock.sleep(POLL_MILLIS)
        }
        val state = onMain {
            "currentTime=${player.currentTime} duration=${player.duration} " +
                "readyState=${player.readyState} paused=${player.paused} " +
                "error=${player.error?.code}/${player.error?.detail}"
        }
        fail("Timed out waiting for $what: $state")
    }

    @Test
    fun playsAnMp4OverHttpIntoASurfaceToTheEnd() {
        withVideo("h264_high_bframes.mp4", WIDTH, HEIGHT, ::playsTheShortVideoToTheEnd)
    }

    @Test
    fun playsAMuxedHlsMediaPlaylistIntoASurfaceToTheEnd() {
        withServedVideo(hlsFiles(), "/$HLS_PLAYLIST", WIDTH, HEIGHT, ::playsTheShortVideoToTheEnd)
    }

    @Test
    fun datedHlsMapsMediaTimeToUnixMilliseconds() {
        val files = hlsFiles().toMutableMap()
        val path = "/$HLS_PLAYLIST"
        val playlist = files.getValue(path).decodeToString()
        files[path] = playlist.replaceFirst(
            "#EXTINF:",
            "#EXT-X-PROGRAM-DATE-TIME:2024-01-01T00:00:00.250Z\n#EXTINF:",
        ).encodeToByteArray()
        withServedVideo(files, path, WIDTH, HEIGHT) { player, _ ->
            awaitPlayback(player) { _, timeline -> timeline.duration.isFinite() }
            onMain {
                assertEquals(1_704_067_200_250L, player.dateAtMillis(0.0))
                assertEquals(1_704_067_201_500L, player.dateAtMillis(1.25))
            }
        }
    }

    @Test
    fun playsAMuxedHlsVariantThatDeclaresItsCodecsIntoASurfaceToTheEnd() {
        val master = "#EXTM3U\n" +
            "#EXT-X-STREAM-INF:BANDWIDTH=200000,RESOLUTION=160x90," +
            "CODECS=\"avc1.4d400b,mp4a.40.2\"\n" +
            "$HLS_PLAYLIST\n"
        val files = hlsFiles() + ("/master.m3u8" to master.toByteArray())
        withServedVideo(files, "/master.m3u8", WIDTH, HEIGHT, ::playsTheShortVideoToTheEnd)
    }

    @Test
    fun playsAnMp4ThroughTheApplicationTransportIntoASurfaceToTheEnd() {
        val files = mapOf("/video.mp4" to asset("h264_high_bframes.mp4"))
        playThroughTheTransport(files, "/video.mp4")
    }

    @Test
    fun playsAnHlsPlaylistThroughTheApplicationTransportIntoASurfaceToTheEnd() {
        playThroughTheTransport(hlsFiles(), "/$HLS_PLAYLIST")
    }

    @Test
    fun aMissingFileFromTheApplicationTransportBecomesAPlaybackError() {
        AssetHttpTransport(emptyMap()).use { transport ->
            val player = onMain { LuxPlayer(httpTransport = transport) }
            try {
                onMain { player.source = "$TRANSPORT_ORIGIN/missing.mp4" }
                awaitOnMain(player, "the error") { it.error != null }
                assertTrue(transport.requests.isNotEmpty())
                assertTrue(transport.failures.toString(), transport.failures.isEmpty())
            } finally {
                onMain { player.close() }
            }
        }
    }

    @Test
    fun aPlayerReleasesItsApplicationTransportWhenItCloses() {
        val before = LuxNative.diagnostics()
        AssetHttpTransport(mapOf("/video.mp4" to asset("h264_high_bframes.mp4"))).use { transport ->
            val player = onMain { LuxPlayer(httpTransport = transport) }
            try {
                onMain { player.source = "$TRANSPORT_ORIGIN/video.mp4" }
                awaitOnMain(player, "the metadata") { !it.duration.isNaN() }
            } finally {
                onMain { player.close() }
            }
        }
        val deadline = SystemClock.elapsedRealtime() + TIMEOUT_MILLIS
        while (!LuxNative.diagnostics().contentEquals(before) && SystemClock.elapsedRealtime() < deadline) {
            SystemClock.sleep(POLL_MILLIS)
        }
        assertArrayEquals(before, LuxNative.diagnostics())
    }

    private fun playThroughTheTransport(files: Map<String, ByteArray>, path: String) {
        AssetHttpTransport(files).use { transport ->
            withSurfacePlayer(
                WIDTH,
                HEIGHT,
                "$TRANSPORT_ORIGIN$path",
                { LuxPlayer(httpTransport = transport) },
                ::playsTheShortVideoToTheEnd,
            )
            assertTrue(transport.requests.any { it.url == "$TRANSPORT_ORIGIN$path" })
            assertTrue(transport.failures.toString(), transport.failures.isEmpty())
        }
    }

    private fun playsTheShortVideoToTheEnd(player: LuxPlayer, frames: AtomicInteger) {
        awaitOnMain(player, "the end of the video") { it.ended }
        onMain {
            assertNull(player.error)
            assertEquals(VIDEO_SECONDS, player.duration, TOLERANCE_SECONDS)
            assertEquals(VIDEO_SECONDS, player.currentTime, TOLERANCE_SECONDS)
        }
        assertTrue("No frame reached the surface", frames.get() > 0)
    }

    private fun hlsFiles(): Map<String, ByteArray> =
        listOf(HLS_PLAYLIST, "hls-fmp4-init.mp4", "hls-fmp4-0.m4s", "hls-fmp4-1.m4s")
            .associate { "/$it" to asset(it) }

    @Test
    fun seekWhilePlayingReachesTheTargetAndThenTheEnd() {
        withVideo("conformance/frame_numbered.mp4", 640, 360) { player: LuxPlayer, frames: AtomicInteger ->
            val trace = mutableListOf<LuxEvent>()
            var framesAtSeekCompletion = 0
            onMain {
                player.listener = LuxPlayerListener { entry ->
                    if (entry is LuxQueueEntry.Event) {
                        when (entry.event.type) {
                            LuxEventType.Seeking, LuxEventType.Ended -> trace.add(entry.event)
                            LuxEventType.Seeked -> {
                                framesAtSeekCompletion = frames.get()
                                trace.add(entry.event)
                            }
                            else -> Unit
                        }
                    }
                }
            }
            awaitOnMain(player, "playback before the seek") { it.currentTime > 0.0 && frames.get() > 0 }
            onMain {
                assertTrue("Playback had already reached the seek target", player.currentTime < SEEK_TARGET)
                assertTrue("Playback paused before the seek", !player.paused)
                player.currentTime = SEEK_TARGET
            }
            awaitOnMain(player, "the end of the numbered clip") {
                it.ended && trace.any { event -> event.type == LuxEventType.Ended }
            }
            onMain {
                assertNull(player.error)
                assertEquals(CONFORMANCE_SECONDS, player.duration, TOLERANCE_SECONDS)
                assertEquals(CONFORMANCE_SECONDS, player.currentTime, TOLERANCE_SECONDS)
                assertEquals(
                    listOf(LuxEventType.Seeking, LuxEventType.Seeked, LuxEventType.Ended),
                    trace.map { it.type },
                )
                assertEquals(SEEK_TARGET, trace[1].currentTime, TOLERANCE_SECONDS)
                assertTrue("No frames reached the surface after the seek", frames.get() > framesAtSeekCompletion)
            }
        }
    }

    @Test
    fun fastSeekMovesPausedOnDemandPlaybackToThePreviousKeyframe() {
        withVideo("conformance/frame_numbered.mp4", 640, 360) { player: LuxPlayer, _: AtomicInteger ->
            val seeked = CountDownLatch(1)
            awaitPlayback(player) { _, timeline -> timeline.currentTime > 0.0 }
            onMain {
                player.pause()
                assertTrue(player.currentTime < FAST_SEEK_KEYFRAME)
                assertTrue(player.readyState > 0)
                assertTrue(player.seekable.any { FAST_SEEK_TARGET in it.start..it.end })
                assertNull(player.targetLatency)
                assertNull(player.dateAtMillis(FAST_SEEK_TARGET))
                assertFalse(player.isAtLiveEdge)
                assertFalse(player.seekToLive())
                player.listener = LuxPlayerListener { entry ->
                    if (entry is LuxQueueEntry.Event && entry.event.type == LuxEventType.Seeked) {
                        seeked.countDown()
                    }
                }
                player.fastSeek(FAST_SEEK_TARGET)
            }
            assertTrue("Fast seek did not complete", seeked.await(TIMEOUT_MILLIS, TimeUnit.MILLISECONDS))
            onMain {
                assertNull(player.error)
                assertTrue(player.paused)
                assertFalse(player.seeking)
                assertEquals(FAST_SEEK_KEYFRAME, player.currentTime, TOLERANCE_SECONDS)
            }
        }
    }

    @Test
    fun playsALocalFileWithASideloadedLocalSubtitleFile() {
        val cache = InstrumentationRegistry.getInstrumentation().targetContext.cacheDir
        val directory = File(cache, "lux local files")
        directory.deleteRecursively()
        assertTrue(directory.mkdirs())
        try {
            val video = File(directory, "numbered caf\u00e9 #1.mp4")
            video.writeBytes(asset("conformance/frame_numbered.mp4"))
            val subtitles = File(directory, "captions 50%.vtt")
            subtitles.writeText("WEBVTT\n\n00:00.000 --> 01:00.000\nFrom a local file\n")
            withSurfacePlayer(640, 360, Uri.fromFile(video).toString(), { LuxPlayer() }) { player, frames ->
                awaitOnMain(player, "the local video") { it.duration.isFinite() }
                val index = onMain {
                    player.addTextTrackFromUrl(LuxTextTrackKind.Subtitles, Uri.fromFile(subtitles).toString())
                        .also { player.setTextTrackMode(it, LuxTextTrackMode.Showing) }
                }
                awaitOnMain(player, "the sideloaded cue") { it.activeCues(index).isNotEmpty() && frames.get() > 0 }
                onMain {
                    assertNull(player.error)
                    assertEquals(CONFORMANCE_SECONDS, player.duration, TOLERANCE_SECONDS)
                    assertEquals("From a local file", player.cues(index).single().runs.single().text)
                }
            }
        } finally {
            directory.deleteRecursively()
        }
    }

    private fun withVideo(
        file: String,
        width: Int,
        height: Int,
        exercise: (LuxPlayer, AtomicInteger) -> Unit,
    ) {
        withServedVideo(mapOf("/video.mp4" to asset(file)), "/video.mp4", width, height, exercise)
    }

    private fun withServedVideo(
        files: Map<String, ByteArray>,
        path: String,
        width: Int,
        height: Int,
        exercise: (LuxPlayer, AtomicInteger) -> Unit,
    ) {
        LuxMediaServer(files).use { server ->
            withSurfacePlayer(width, height, server.url(path), { LuxPlayer() }, exercise)
        }
    }

    private fun withSurfacePlayer(
        width: Int,
        height: Int,
        source: String,
        create: () -> LuxPlayer,
        exercise: (LuxPlayer, AtomicInteger) -> Unit,
    ) {
        val frames = AtomicInteger()
        val thread = HandlerThread("lux-frames").apply { start() }
        try {
            ImageReader.newInstance(width, height, ImageFormat.PRIVATE, IMAGES).use { reader ->
                reader.setOnImageAvailableListener(
                    { images ->
                        images.acquireLatestImage()?.use { frames.incrementAndGet() }
                    },
                    Handler(thread.looper),
                )
                val player: LuxPlayer = onMain(create)
                try {
                    onMain {
                        player.setVideoSurface(reader.surface)
                        player.source = source
                        player.play()
                    }
                    exercise(player, frames)
                } finally {
                    onMain { player.close() }
                }
            }
        } finally {
            thread.quitSafely()
        }
    }

    @Test
    fun playsAnMp4OverHttpIntoTheReplacementSurfaceToTheEnd() {
        ImageReader.newInstance(WIDTH, HEIGHT, ImageFormat.PRIVATE, IMAGES).use { previous ->
            ImageReader.newInstance(WIDTH, HEIGHT, ImageFormat.PRIVATE, IMAGES).use { replacement ->
                val thread = HandlerThread("lux-frames").apply { start() }
                try {
                    playIntoReplacementSurface(previous, replacement, Handler(thread.looper))
                } finally {
                    thread.quitSafely()
                    thread.join()
                }
            }
        }
    }

    private fun playIntoReplacementSurface(previous: ImageReader, replacement: ImageReader, handler: Handler) {
        val frameReceived = CountDownLatch(1)
        replacement.setOnImageAvailableListener(
            { source -> source.acquireLatestImage()?.use { frameReceived.countDown() } },
            handler,
        )
        LuxMediaServer(mapOf("/video.mp4" to asset("h264_high_bframes.mp4"))).use { server ->
            val finished = CountDownLatch(1)
            val player = onMain { LuxPlayer() }
            try {
                onMain {
                    player.listener = LuxPlayerListener { entry ->
                        if (entry is LuxQueueEntry.Event &&
                            (entry.event.type == LuxEventType.Ended || entry.event.type == LuxEventType.Error)
                        ) {
                            finished.countDown()
                        }
                    }
                    player.setVideoSurface(previous.surface)
                    player.setVideoSurface(replacement.surface)
                    player.source = server.url("/video.mp4")
                    player.play()
                }
                assertTrue("Playback did not finish", finished.await(TIMEOUT_MILLIS, TimeUnit.MILLISECONDS))
                onMain {
                    assertNull(player.error?.message, player.error)
                    assertTrue(player.ended)
                    assertEquals(VIDEO_SECONDS, player.duration, TOLERANCE_SECONDS)
                    assertEquals(VIDEO_SECONDS, player.currentTime, TOLERANCE_SECONDS)
                }
                assertTrue(
                    "No frame reached the replacement surface",
                    frameReceived.await(TIMEOUT_MILLIS, TimeUnit.MILLISECONDS),
                )
                onMain { player.setVideoSurface(null) }
                previous.acquireLatestImage().use {
                    assertNull("A frame reached the old surface", it)
                }
            } finally {
                onMain { player.close() }
            }
        }
    }

    @Test
    fun playsAudioOverHttpToTheEnd() {
        LuxMediaServer(mapOf("/audio.m4a" to asset("aac_lc.m4a"))).use { server ->
            val player = onMain { LuxPlayer() }
            try {
                onMain {
                    player.source = server.url("/audio.m4a")
                    player.play()
                }
                awaitOnMain(player, "the end of the audio") { it.ended }
                onMain {
                    assertNull(player.error)
                    assertNotNull("The AudioTrack sink counts underruns", player.statistics.audioUnderruns)
                }
            } finally {
                onMain { player.close() }
            }
        }
    }

    @Test
    fun resumesDashAudioAfterTheDefaultNetworkChanges() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val connectivity = checkNotNull(instrumentation.targetContext.getSystemService(ConnectivityManager::class.java))
        val original = connectivity.activeNetwork
        val capabilities = original?.let(connectivity::getNetworkCapabilities)
        val radio = when {
            capabilities?.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) == true -> "wifi"
            capabilities?.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) == true -> "data"
            else -> null
        }
        assumeTrue("The device needs a default Wi-Fi or mobile network", radio != null)
        val segments = listOf("/dash-init-1.mp4", "/dash-1-1.m4s", DASH_STALLED_SEGMENT, "/dash-1-3.m4s")
        val files = segments.associateWith { asset(it.removePrefix("/")) } + (DASH_MANIFEST to audioMpd.toByteArray())
        LuxMediaServer(files, DASH_STALLED_SEGMENT).use { server ->
            val player = onMain { LuxPlayer() }
            try {
                val generation = onMain {
                    player.setSetting("buffer.start_threshold_ms", "250")
                    player.setSetting("network.http.read_timeout_ms", "120000")
                    player.source = server.url(DASH_MANIFEST)
                    player.play()
                    player.loadGeneration
                }
                awaitPlayback(player) { _, timeline -> timeline.currentTime > 0.15 }
                assertTrue("The second media segment was never requested", server.awaitStalledResponse(TIMEOUT_MILLIS))
                assertEquals(1, server.stalledPathGetCount)

                replaceDefaultNetwork(connectivity, checkNotNull(original), checkNotNull(radio))

                awaitPlayback(player) { state, _ -> state.ended }
                assertTrue("Lux never requested the stalled segment again", server.stalledPathGetCount > 1)
                onMain {
                    assertEquals(generation, player.loadGeneration)
                    assertEquals(2.0, player.currentTime, TOLERANCE_SECONDS)
                }
            } finally {
                onMain { player.close() }
            }
        }
    }

    private fun awaitPlayback(player: LuxPlayer, reached: (LuxPlaybackState, LuxTimeline) -> Boolean) {
        val state = runBlocking {
            withTimeout(TIMEOUT_MILLIS) {
                player.playbackState.combine(player.timeline) { state, timeline -> state to timeline }
                    .first { (state, timeline) -> state.error != null || reached(state, timeline) }
                    .first
            }
        }
        assertNull("Playback failed: ${state.error?.detail}", state.error)
    }

    private fun replaceDefaultNetwork(connectivity: ConnectivityManager, original: Network, radio: String) {
        val departed = CountDownLatch(1)
        val replacement = CountDownLatch(1)
        val callback = object : ConnectivityManager.NetworkCallback() {
            override fun onLost(network: Network) {
                if (network == original) {
                    departed.countDown()
                }
            }

            override fun onAvailable(network: Network) {
                if (network != original) {
                    departed.countDown()
                    replacement.countDown()
                }
            }
        }
        assertEquals(original, connectivity.activeNetwork)
        connectivity.registerDefaultNetworkCallback(callback)
        try {
            try {
                shell("svc $radio disable")
                assertTrue("The original network stayed available", departed.await(TIMEOUT_MILLIS, TimeUnit.MILLISECONDS))
            } finally {
                shell("svc $radio enable")
            }
            assertTrue("No replacement default network appeared", replacement.await(TIMEOUT_MILLIS, TimeUnit.MILLISECONDS))
        } finally {
            connectivity.unregisterNetworkCallback(callback)
        }
    }

    private fun shell(command: String) {
        val output = InstrumentationRegistry.getInstrumentation().uiAutomation.executeShellCommand(command)
        ParcelFileDescriptor.AutoCloseInputStream(output).use { it.readBytes() }
    }

    @Test
    fun playsPcmFromAMovToTheEnd() {
        LuxMediaServer(mapOf("/pcm.mov" to asset("pcm_s16le.mov"))).use { server ->
            val player = onMain { LuxPlayer() }
            try {
                onMain {
                    player.source = server.url("/pcm.mov")
                    player.play()
                }
                awaitOnMain(player, "the end of the PCM audio") { it.ended || it.error != null }
                onMain {
                    assertNull(player.error)
                    assertEquals(AUDIO_SECONDS, player.currentTime, TOLERANCE_SECONDS)
                }
            } finally {
                onMain { player.close() }
            }
        }
    }

    @Test
    fun playsAlacOnlyWhereTheDeviceListsADecoder() {
        val listed = MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos.any { codec ->
            !codec.isEncoder && codec.supportedTypes.any { it.equals("audio/alac", ignoreCase = true) }
        }
        LuxMediaServer(mapOf("/alac.m4a" to asset("alac.m4a"))).use { server ->
            val player = onMain { LuxPlayer() }
            try {
                onMain {
                    player.source = server.url("/alac.m4a")
                    player.play()
                }
                awaitOnMain(player, "the end of the ALAC audio or an error") { it.ended || it.error != null }
                onMain {
                    if (listed) {
                        assertNull(player.error)
                    } else {
                        assertNotNull(player.error)
                    }
                }
            } finally {
                onMain { player.close() }
            }
        }
    }

    @Test
    fun aMissingFileIsReportedAsAnError() {
        LuxMediaServer(emptyMap()).use { server ->
            val player = onMain { LuxPlayer() }
            try {
                onMain { player.source = server.url("/missing.mp4") }
                awaitOnMain(player, "an error") { it.error != null }
                onMain { assertNotNull(player.error?.detail) }
            } finally {
                onMain { player.close() }
            }
        }
    }

    private companion object {
        const val WIDTH = 160
        const val HEIGHT = 96
        const val DASH_MANIFEST = "/audio.mpd"
        const val DASH_STALLED_SEGMENT = "/dash-1-2.m4s"
        const val HLS_PLAYLIST = "hls-fmp4.m3u8"
        const val IMAGES = 4
        const val VIDEO_SECONDS = 2.0
        const val CONFORMANCE_SECONDS = 10.0
        const val SEEK_TARGET = 6.0
        const val FAST_SEEK_TARGET = 8.625
        const val FAST_SEEK_KEYFRAME = 8.0
        const val AUDIO_SECONDS = 1.0
        const val TOLERANCE_SECONDS = 0.25
        const val TRANSPORT_ORIGIN = "https://media.lux.test"
        const val TIMEOUT_MILLIS = 30_000L
        const val POLL_MILLIS = 50L
        val audioMpd = """
            <MPD xmlns="urn:mpeg:dash:schema:mpd:2011" type="static"
                 profiles="urn:mpeg:dash:profile:isoff-live:2011"
                 mediaPresentationDuration="PT2S" minBufferTime="PT0.25S">
              <Period start="PT0S">
                <AdaptationSet contentType="audio" mimeType="audio/mp4" segmentAlignment="true">
                  <Representation id="1" codecs="mp4a.40.2" bandwidth="47441" audioSamplingRate="48000">
                    <SegmentTemplate timescale="48000" initialization="dash-init-1.mp4"
                                     media="dash-1-${'$'}Number${'$'}.m4s" startNumber="1">
                      <SegmentTimeline>
                        <S t="0" d="45056"/>
                        <S d="48128"/>
                        <S d="2816"/>
                      </SegmentTimeline>
                    </SegmentTemplate>
                  </Representation>
                </AdaptationSet>
              </Period>
            </MPD>
        """.trimIndent()
    }
}
