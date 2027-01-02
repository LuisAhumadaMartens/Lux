package cat.lux.ima

import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.core.LuxPlayer
import com.google.ads.interactivemedia.v3.api.AdDisplayContainer
import com.google.ads.interactivemedia.v3.api.AdEvent
import com.google.ads.interactivemedia.v3.api.AdsLoader
import com.google.ads.interactivemedia.v3.api.AdsManager
import com.google.ads.interactivemedia.v3.api.AdsManagerLoadedEvent
import java.lang.reflect.Proxy
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxImaLifecycleTest {
    @Test
    fun closeRejectsRequestsFromBreakEnd() = withProvider { ads, sessions ->
        val first = startBreak(ads, sessions)
        var failure: Throwable? = null
        ads.listener = object : LuxImaAdsListener {
            override fun onAdEvent(event: LuxImaAdEvent) {
                if (event.type == LuxImaAdEventType.BreakEnded) {
                    failure = runCatching { ads.requestAdsFromResponse("nested") }.exceptionOrNull()
                }
            }
        }
        ads.close()
        assertTrue(failure is IllegalStateException)
        assertEquals(1, sessions.size)
        first.assertReleased()
    }

    @Test
    fun requestFromBreakEndSupersedesTheOuterRequest() = withProvider { ads, sessions ->
        val first = startBreak(ads, sessions)
        lateinit var nested: FakeSession
        ads.listener = object : LuxImaAdsListener {
            override fun onAdEvent(event: LuxImaAdEvent) {
                if (event.type == LuxImaAdEventType.BreakEnded) {
                    ads.requestAdsFromResponse("nested")
                    nested = sessions.last()
                }
            }
        }
        ads.requestAdsFromResponse("outer")
        first.assertReleased()
        assertEquals(listOf(first, nested), sessions)
        nested.load()
        nested.emit(AdEvent.AdEventType.LOADED)
        assertEquals(1, nested.starts)
        ads.close()
        nested.assertReleased()
    }

    @Test
    fun closeFromLoadedDoesNotStartTheDestroyedManager() = withProvider { ads, sessions ->
        ads.requestAdsFromResponse("first")
        val first = sessions.single()
        first.load()
        ads.listener = object : LuxImaAdsListener {
            override fun onAdEvent(event: LuxImaAdEvent) {
                if (event.type == LuxImaAdEventType.Loaded) ads.close()
            }
        }
        first.emit(AdEvent.AdEventType.LOADED)
        first.assertReleased()
        assertEquals(0, first.starts)
    }

    @Test
    fun replacementFromObstructionCallbackSuppressesTheOldBreakStart() = withProvider { ads, sessions ->
        val events = mutableListOf<LuxImaAdEventType>()
        ads.listener = object : LuxImaAdsListener {
            override fun onObstructionsRegistered(count: Int) {
                ads.requestAdsFromResponse("replacement")
            }

            override fun onAdEvent(event: LuxImaAdEvent) {
                events.add(event.type)
            }
        }
        ads.requestAdsFromResponse("first")
        val first = sessions.single()
        first.load()
        first.emit(AdEvent.AdEventType.CONTENT_PAUSE_REQUESTED)
        first.assertReleased()
        assertEquals(2, sessions.size)
        assertFalse(ads.isInAdBreak)
        assertFalse(events.contains(LuxImaAdEventType.BreakStarted))
    }

    @Test
    fun reloadOfSameUrlRetiresTheOldSessionAndRejectsItsLateEvents() {
        val retired = CountDownLatch(1)
        var player: LuxPlayer? = null
        var ads: LuxImaAds? = null
        lateinit var first: FakeSession
        try {
            onMain {
                val content = LuxPlayer(headless = true).also { player = it }
                content.source = "file:///missing-lux-lifecycle-test.mp4"
                val sessions = mutableListOf<FakeSession>()
                val provider = provider(content, sessions).also { ads = it }
                first = startBreak(provider, sessions)
                first.onRelease = retired::countDown

                val source = content.source
                content.load()
                assertEquals(source, content.source)
                first.emit(AdEvent.AdEventType.LOADED)
                assertEquals(0, first.starts)
                assertFalse(provider.isInAdBreak)
            }
            assertTrue("The old ad session must be released on loadstart", retired.await(10, TimeUnit.SECONDS))
            onMain { first.assertReleased() }
        } finally {
            onMain {
                ads?.close()
                player?.close()
            }
        }
    }

    private fun startBreak(ads: LuxImaAds, sessions: List<FakeSession>): FakeSession {
        ads.requestAdsFromResponse("first")
        return sessions.single().also {
            it.load()
            it.emit(AdEvent.AdEventType.CONTENT_PAUSE_REQUESTED)
            assertTrue(ads.isInAdBreak)
        }
    }

    private fun withProvider(test: (LuxImaAds, List<FakeSession>) -> Unit) = onMain {
        LuxPlayer(headless = true).use { player ->
            val sessions = mutableListOf<FakeSession>()
            provider(player, sessions).use { ads -> test(ads, sessions) }
        }
    }

    private fun provider(player: LuxPlayer, sessions: MutableList<FakeSession>) =
        LuxImaAds(player, null) {
            val session = FakeSession().also(sessions::add)
            session.container to session.loader
        }

    private fun onMain(block: () -> Unit) {
        var result: Result<Unit>? = null
        InstrumentationRegistry.getInstrumentation().runOnMainSync { result = runCatching(block) }
        result!!.getOrThrow()
    }

    private class FakeSession {
        private lateinit var loaded: AdsLoader.AdsLoadedListener
        private lateinit var events: AdEvent.AdEventListener
        var starts = 0
        var onRelease: () -> Unit = {}
        private var loaderReleases = 0
        private var managerDestroys = 0
        private var containerDestroys = 0

        val container = fake<AdDisplayContainer> { method, _ ->
            when (method) {
                "destroy" -> {
                    containerDestroys++
                    null
                }
                "unregisterAllFriendlyObstructions" -> null
                else -> error(method)
            }
        }

        val loader = fake<AdsLoader> { method, args ->
            when (method) {
                "addAdsLoadedListener" -> {
                    loaded = args.single() as AdsLoader.AdsLoadedListener
                    null
                }
                "release" -> {
                    loaderReleases++
                    onRelease()
                    null
                }
                "addAdErrorListener", "contentComplete", "requestAds" -> null
                else -> error(method)
            }
        }

        private val manager = fake<AdsManager> { method, args ->
            when (method) {
                "addAdEventListener" -> {
                    events = args.single() as AdEvent.AdEventListener
                    null
                }
                "getAdCuePoints" -> listOf(0f, 5f)
                "start" -> {
                    starts++
                    null
                }
                "destroy" -> {
                    managerDestroys++
                    null
                }
                "addAdErrorListener", "init" -> null
                else -> error(method)
            }
        }

        fun load() {
            loaded.onAdsManagerLoaded(fake<AdsManagerLoadedEvent> { method, _ ->
                when (method) {
                    "getAdsManager" -> manager
                    else -> error(method)
                }
            })
        }

        fun emit(type: AdEvent.AdEventType) {
            events.onAdEvent(fake<AdEvent> { method, _ ->
                when (method) {
                    "getType" -> type
                    "getAd" -> null
                    else -> error(method)
                }
            })
        }

        fun assertReleased() {
            assertEquals(1, managerDestroys)
            assertEquals(1, loaderReleases)
            assertEquals(1, containerDestroys)
        }
    }

    private companion object {
        inline fun <reified T> fake(crossinline invoke: (String, Array<out Any?>) -> Any?): T =
            T::class.java.cast(
                Proxy.newProxyInstance(T::class.java.classLoader, arrayOf(T::class.java)) { _, method, args ->
                    invoke(method.name, args.orEmpty())
                },
            )!!
    }
}
