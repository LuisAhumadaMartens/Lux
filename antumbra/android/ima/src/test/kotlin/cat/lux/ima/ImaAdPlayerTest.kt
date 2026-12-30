package cat.lux.ima

import cat.lux.core.LuxLinearAd
import com.google.ads.interactivemedia.v3.api.AdPodInfo
import com.google.ads.interactivemedia.v3.api.player.AdMediaInfo
import com.google.ads.interactivemedia.v3.api.player.VideoAdPlayer
import com.google.ads.interactivemedia.v3.api.player.VideoProgressUpdate
import java.lang.reflect.Proxy
import org.junit.Assert.assertEquals
import org.junit.Test

private class FakePipeline : ImaPipeline {
    val calls = mutableListOf<String>()
    var accepts = true
    override var prepared: LuxLinearAd? = null
    override var current: LuxLinearAd? = null
    override var volumePercent = 40

    override fun prepare(url: String): Boolean {
        calls.add("prepare $url")
        return accepts
    }

    override fun discardPrepared() {
        calls.add("discard")
    }

    override fun start(url: String, breakId: String): Boolean {
        calls.add("start $url $breakId")
        return accepts
    }

    override fun setPaused(paused: Boolean) {
        calls.add("paused $paused")
    }

    override fun setBreakTime(seconds: Double) {
        calls.add("time $seconds")
    }

    override fun end() {
        calls.add("end")
    }
}

private fun ad(
    position: Double = 0.0,
    duration: Double? = 10.0,
    readyState: Int = 4,
    complete: Boolean = false,
    vastError: Int = 0,
) = LuxLinearAd(position, duration, readyState, false, complete, vastError)

class ImaAdPlayerTest {
    private val pipeline = FakePipeline()
    private val events = mutableListOf<String>()
    private val ticks = ArrayDeque<() -> Unit>()
    private val player = ImaAdPlayer(pipeline, { ticks.add(it) }, { "break" })
    private val first = AdMediaInfo("first.mp4")
    private val second = AdMediaInfo("second.mp4")
    private val pod = proxy(AdPodInfo::class.java) { _, _ -> null }

    init {
        player.addCallback(
            proxy(VideoAdPlayer.VideoAdPlayerCallback::class.java) { name, arguments ->
                val media = arguments.firstOrNull() as? AdMediaInfo
                events.add("$name ${media?.url}")
                null
            },
        )
    }

    private fun <T : Any> proxy(type: Class<T>, answer: (String, List<Any?>) -> Any?): T =
        type.cast(
            Proxy.newProxyInstance(type.classLoader, arrayOf(type)) { self, method, arguments ->
                when (method.name) {
                    "hashCode" -> System.identityHashCode(self)
                    "equals" -> self === arguments?.firstOrNull()
                    "toString" -> type.simpleName
                    else -> answer(method.name, arguments?.toList().orEmpty())
                }
            },
        )!!

    private fun tick() {
        ticks.removeFirstOrNull()?.invoke()
    }

    @Test
    fun aLoadedAdIsReportedOnceItsMediaHasOpened() {
        player.loadAd(first, pod)
        pipeline.prepared = ad(readyState = 0)
        tick()
        assertEquals(emptyList<String>(), events)

        pipeline.prepared = ad(readyState = 1)
        tick()

        assertEquals(listOf("onLoaded first.mp4"), events)
        assertEquals(listOf("prepare first.mp4"), pipeline.calls)
        assertEquals(0, ticks.size)
    }

    @Test
    fun anAdThatCannotBeOpenedReportsAnErrorOutsideTheLoadCall() {
        pipeline.accepts = false
        player.loadAd(first, pod)
        assertEquals(emptyList<String>(), events)

        tick()

        assertEquals(listOf("onError first.mp4"), events)
    }

    @Test
    fun aMediaErrorWhilePreparingReportsAnError() {
        player.loadAd(first, pod)
        pipeline.prepared = ad(readyState = 0, vastError = 403)

        tick()

        assertEquals(listOf("onError first.mp4"), events)
    }

    @Test
    fun anAdPlaysReportsProgressAndEndsOnce() {
        player.loadAd(first, pod)
        pipeline.prepared = ad(readyState = 1)
        tick()
        player.playAd(first)
        pipeline.current = ad(position = 2.5)
        tick()
        pipeline.current = ad(position = 10.0, complete = true)
        tick()
        tick()

        assertEquals(
            listOf(
                "onLoaded first.mp4",
                "onPlay first.mp4",
                "onAdProgress first.mp4",
                "onAdProgress first.mp4",
                "onEnded first.mp4",
            ),
            events,
        )
        assertEquals("start first.mp4 break", pipeline.calls[1])
    }

    @Test
    fun pauseAndPlayReachThePipelineAndTheSdk() {
        player.playAd(first)
        player.pauseAd(first)
        player.pauseAd(first)
        player.playAd(first)

        assertEquals(listOf("onPlay first.mp4", "onPause first.mp4", "onResume first.mp4"), events)
        assertEquals(
            listOf("start first.mp4 break", "paused false", "paused true", "paused false"),
            pipeline.calls,
        )
    }

    @Test
    fun theNextAdOfAPodPlaysWhenThePausedOneWasSkipped() {
        player.playAd(first)
        player.pauseAd(first)
        player.stopAd(first)
        player.playAd(second)

        assertEquals(listOf("start second.mp4 break", "paused false"), pipeline.calls.takeLast(2))
    }

    @Test
    fun aStarvedAdReportsBufferingOnce() {
        player.playAd(first)
        pipeline.current = ad(readyState = 2)
        tick()
        tick()

        assertEquals(1, events.count { it.startsWith("onBuffering") })
    }

    @Test
    fun aPlaybackErrorReportsAnErrorAndStopsPolling() {
        player.playAd(first)
        pipeline.current = ad(vastError = 405)
        tick()

        assertEquals(listOf("onPlay first.mp4", "onError first.mp4"), events)
        assertEquals(0, ticks.size)
    }

    @Test
    fun theBreakTimeCarriesOverToTheNextAdOfAPod() {
        player.playAd(first)
        pipeline.current = ad(position = 10.0, complete = true)
        tick()
        player.stopAd(first)
        player.playAd(second)
        pipeline.current = ad(position = 1.0)
        tick()

        assertEquals("time 11.0", pipeline.calls.last())
    }

    @Test
    fun progressIsNotReadyWithoutAPlayingAd() {
        assertEquals(VideoProgressUpdate.VIDEO_TIME_NOT_READY, player.adProgress)

        player.playAd(first)
        pipeline.current = ad(position = 1.5)

        assertEquals(1500L, player.adProgress.currentTimeMs)
        assertEquals(10000L, player.adProgress.durationMs)
        assertEquals(40, player.volume)
    }

    @Test
    fun endingTheBreakGivesTheOutputBackOnce() {
        player.playAd(first)
        player.endBreak()
        player.endBreak()

        assertEquals(1, pipeline.calls.count { it == "end" })
    }
}
