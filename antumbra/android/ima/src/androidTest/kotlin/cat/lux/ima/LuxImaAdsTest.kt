package cat.lux.ima

import android.accessibilityservice.AccessibilityServiceInfo
import android.app.UiAutomation
import android.content.pm.PackageManager
import android.graphics.Rect
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.accessibility.AccessibilityNodeInfo
import androidx.test.core.app.ActivityScenario
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxUiLayout
import cat.lux.LuxUiPresentation
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxUi
import cat.lux.settings.LuxSettings
import cat.lux.testing.LuxMediaServer
import java.util.concurrent.Callable
import java.util.concurrent.FutureTask
import java.util.concurrent.TimeUnit
import java.util.concurrent.TimeoutException
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

private const val TIMEOUT_MILLIS = 90_000L
private const val POLL_MILLIS = 100L
private const val KEY_INTERVAL_MILLIS = 1_000L
private const val MIDROLL_SECONDS = 3.0
private const val RESUME_TOLERANCE_SECONDS = 0.1
private const val SHORT_AD = "/short.mp4"
private const val LONG_AD = "/long.mp4"
private const val CONTENT = "/content.mp4"
private val SKIP_LABEL = Regex("Skip( Ads?)?( Button)?", RegexOption.IGNORE_CASE)

private class Recorder(private val player: LuxPlayer) : LuxImaAdsListener {
    val events = mutableListOf<LuxImaAdEventType>()
    val errors = mutableListOf<String>()
    val contentPositionsAtBreakEnd = mutableListOf<Double>()
    var registered = -1
    var unregistrations = 0

    override fun onAdEvent(event: LuxImaAdEvent) {
        events.add(event.type)
        if (event.type == LuxImaAdEventType.BreakEnded) {
            contentPositionsAtBreakEnd.add(player.currentTime)
        }
    }

    override fun onAdError(code: Int, message: String) {
        errors.add("$code $message")
    }

    override fun onObstructionsRegistered(count: Int) {
        registered = count
    }

    override fun onObstructionsUnregistered() {
        unregistrations += 1
    }

    fun count(type: LuxImaAdEventType): Int = events.count { it == type }

    override fun toString(): String = "events=$events errors=$errors"
}

private class Playback(
    val player: LuxPlayer,
    val ads: LuxImaAds,
    val recorder: Recorder,
) {
    var lastKeyPress = 0L
    var contentPositionDuringAd: Double? = null
}

@RunWith(AndroidJUnit4::class)
class LuxImaAdsTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val mainHandler = Handler(Looper.getMainLooper())

    private fun <T> onMain(block: () -> T): T {
        var result: Result<T>? = null
        instrumentation.runOnMainSync { result = runCatching(block) }
        return result!!.getOrThrow()
    }

    private fun asset(name: String): ByteArray =
        instrumentation.context.assets.open(name).use { it.readBytes() }

    private fun await(description: () -> String, between: () -> Unit = {}, condition: () -> Boolean) {
        val deadline = SystemClock.elapsedRealtime() + TIMEOUT_MILLIS
        var delay = 0L
        while (true) {
            val check = FutureTask(Callable { condition() })
            mainHandler.postDelayed(check, delay)
            val complete = try {
                check.get((deadline - SystemClock.elapsedRealtime()).coerceAtLeast(0), TimeUnit.MILLISECONDS)
            } catch (error: TimeoutException) {
                throw AssertionError(onMain(description), error)
            } finally {
                mainHandler.removeCallbacks(check)
            }
            if (complete) return
            between()
            delay = POLL_MILLIS
        }
    }

    private fun inline(mediaUrl: String, seconds: Int, linearAttributes: String = ""): String =
        """
        <VAST version="3.0"><Ad id="lux"><InLine><AdSystem>Lux</AdSystem><AdTitle>Lux</AdTitle>
        <Impression><![CDATA[about:blank]]></Impression>
        <Creatives><Creative><Linear $linearAttributes><Duration>00:00:0$seconds</Duration><MediaFiles>
        <MediaFile delivery="progressive" type="video/mp4" width="320" height="180"><![CDATA[$mediaUrl]]></MediaFile>
        </MediaFiles></Linear></Creative></Creatives></InLine></Ad></VAST>
        """.trimIndent()

    private fun vmap(ad: String, vararg breaks: Pair<String, String>): String {
        val entries = breaks.joinToString("") { (offset, id) ->
            """<vmap:AdBreak timeOffset="$offset" breakType="linear" breakId="$id">""" +
                """<vmap:AdSource id="$id-ad"><vmap:VASTAdData>$ad</vmap:VASTAdData></vmap:AdSource>""" +
                "</vmap:AdBreak>"
        }
        return """<vmap:VMAP xmlns:vmap="http://www.iab.net/videosuite/vmap" version="1.0">$entries</vmap:VMAP>"""
    }

    private fun play(
        response: (LuxMediaServer, MutableMap<String, ByteArray>) -> String,
        until: LuxImaAdEventType = LuxImaAdEventType.AllAdsCompleted,
        midrollCueSeconds: Double? = null,
        remote: (Playback) -> Unit = {},
        check: (Playback) -> Unit,
    ) {
        val files =
            mutableMapOf(
                CONTENT to asset("abr_high_320x180.mp4"),
                LONG_AD to asset("abr_high_320x180.mp4"),
                SHORT_AD to asset("progressive_faststart.mp4"),
            )
        LuxMediaServer(files).use { server ->
            val xml = response(server, files)
            ActivityScenario.launch(ImaTestActivity::class.java).use { scenario ->
                lateinit var activity: ImaTestActivity
                scenario.onActivity { activity = it }
                await({ "The surface did not appear" }) { activity.surface != null }
                val playback =
                    onMain {
                        val player = LuxPlayer()
                        player.setVideoSurface(activity.surface)
                        val ui = LuxUi(player, LuxUiLayout.Mobile)
                        val ads = LuxImaAds(activity, player, activity.adContainer, ui)
                        val recorder = Recorder(player)
                        ads.listener = recorder
                        val controls = View(activity)
                        activity.adContainer.addView(controls, 1, 1)
                        ads.addFriendlyObstruction(controls, LuxImaObstructionPurpose.VideoControls, "Player controls")
                        player.source = server.url(CONTENT)
                        ads.requestAdsFromResponse(xml)
                        if (midrollCueSeconds == null) player.play()
                        Playback(player, ads, recorder)
                    }
                try {
                    if (midrollCueSeconds != null) {
                        await({ "IMA did not register the $midrollCueSeconds s cue: ${playback.recorder}" }) {
                            playback.recorder.errors.isNotEmpty() ||
                                playback.player.adBreaks.any { it.contentStart == midrollCueSeconds }
                        }
                        onMain {
                            assertEquals(playback.recorder.toString(), emptyList<String>(), playback.recorder.errors)
                            playback.player.play()
                        }
                    }
                    await({ "Expected $until: ${playback.recorder}" }, between = { remote(playback) }) {
                        playback.player.linearAd?.let {
                            if (it.position > 0.0 && playback.contentPositionDuringAd == null) {
                                playback.contentPositionDuringAd = playback.player.currentTime
                            }
                        }
                        playback.recorder.errors.isNotEmpty() || until in playback.recorder.events
                    }
                    assertEquals(playback.recorder.toString(), emptyList<String>(), playback.recorder.errors)
                    check(playback)
                } finally {
                    onMain {
                        playback.ads.close()
                        playback.player.close()
                    }
                }
            }
        }
    }

    private fun assertContentResumes(playback: Playback, heldPosition: Double? = null) {
        assertFalse(onMain { playback.ads.isInAdBreak })
        val position = onMain { playback.player.currentTime }
        await({ "The content did not resume after $position: ${playback.recorder}" }) {
            val current = playback.player.currentTime
            if (heldPosition == null) return@await current > position + 0.2 || playback.player.ended
            assertTrue(
                "Content jumped back to $current from $heldPosition",
                current >= heldPosition - RESUME_TOLERANCE_SECONDS,
            )
            assertFalse("Content ended before resuming at $heldPosition", playback.player.ended)
            current > heldPosition + 0.2
        }
    }

    @Test
    fun aSingleAdPlaysThroughTheLuxPipelineAndTheContentResumes() {
        play({ server, _ -> inline(server.url(SHORT_AD), 2) }) { playback ->
            val recorder = playback.recorder
            assertEquals(recorder.toString(), 1, recorder.count(LuxImaAdEventType.Started))
            assertEquals(recorder.toString(), 1, recorder.count(LuxImaAdEventType.Completed))
            assertEquals(recorder.toString(), 1, recorder.count(LuxImaAdEventType.BreakEnded))
            assertTrue("The ad never played in the Lux pipeline", playback.contentPositionDuringAd != null)
            assertEquals(1, recorder.registered)
            assertEquals(1, recorder.unregistrations)
            assertContentResumes(playback)
        }
    }

    private fun pressCentreOnceSkippable(playback: Playback) {
        val offered =
            onMain {
                LuxImaAdEventType.SkippableStateChanged in playback.recorder.events &&
                    LuxImaAdEventType.Skipped !in playback.recorder.events
            }
        if (offered && SystemClock.elapsedRealtime() - playback.lastKeyPress > KEY_INTERVAL_MILLIS) {
            playback.lastKeyPress = SystemClock.elapsedRealtime()
            instrumentation.sendKeyDownUpSync(KeyEvent.KEYCODE_DPAD_CENTER)
        }
    }

    @Test
    fun aSkippableMidrollReturnsToTheHeldContentPosition() {
        val television =
            instrumentation.context.packageManager.hasSystemFeature(PackageManager.FEATURE_LEANBACK)
        if (television) instrumentation.setInTouchMode(false)
        play(
            { server, _ ->
                val ad = inline(server.url(LONG_AD), 8, "skipoffset=\"00:00:02\"")
                vmap(ad, "00:00:03.000" to "mid")
            },
            until = LuxImaAdEventType.BreakEnded,
            midrollCueSeconds = MIDROLL_SECONDS,
            remote = { if (television) pressCentreOnceSkippable(it) },
        ) { playback ->
            val recorder = playback.recorder
            val heldPosition = checkNotNull(playback.contentPositionDuringAd) { "The mid-roll never played" }
            assertTrue(
                "The mid-roll started at $heldPosition",
                heldPosition >= MIDROLL_SECONDS - RESUME_TOLERANCE_SECONDS,
            )
            onMain {
                assertEquals(recorder.toString(), 1, recorder.contentPositionsAtBreakEnd.size)
                assertEquals(
                    "Content position when IMA releases the mid-roll",
                    heldPosition,
                    recorder.contentPositionsAtBreakEnd.single(),
                    RESUME_TOLERANCE_SECONDS,
                )
            }
            assertContentResumes(playback, heldPosition)
            await({ "Expected AllAdsCompleted: $recorder" }) {
                recorder.errors.isNotEmpty() || LuxImaAdEventType.AllAdsCompleted in recorder.events
            }
            onMain {
                assertEquals(recorder.toString(), emptyList<String>(), recorder.errors)
                assertTrue(recorder.toString(), LuxImaAdEventType.SkippableStateChanged in recorder.events)
                assertEquals(recorder.toString(), if (television) 1 else 0, recorder.count(LuxImaAdEventType.Skipped))
                assertEquals(recorder.toString(), if (television) 0 else 1, recorder.count(LuxImaAdEventType.Completed))
            }
        }
    }

    @Test
    fun fullscreenComposeHostKeepsImaVisibleAndRoutesInputToSkip() {
        val television = instrumentation.context.packageManager.hasSystemFeature(PackageManager.FEATURE_LEANBACK)
        if (television) instrumentation.setInTouchMode(false)
        val automation = if (television) null else instrumentation.uiAutomation
        val originalFlags = automation?.serviceInfo?.flags
        try {
            if (automation != null && originalFlags != null) {
                automation.serviceInfo = automation.serviceInfo.apply {
                    flags = originalFlags or AccessibilityServiceInfo.FLAG_RETRIEVE_INTERACTIVE_WINDOWS or
                        AccessibilityServiceInfo.FLAG_INCLUDE_NOT_IMPORTANT_VIEWS
                }
            }
            playFullscreenAd(television, automation)
        } finally {
            if (automation != null && originalFlags != null) {
                automation.serviceInfo = automation.serviceInfo.apply { flags = originalFlags }
            }
        }
    }

    private fun playFullscreenAd(television: Boolean, automation: UiAutomation?) {
        val files = mapOf(CONTENT to asset("progressive_faststart.mp4"), LONG_AD to asset("abr_high_320x180.mp4"))
        LuxMediaServer(files).use { server ->
            ActivityScenario.launch(ImaFullscreenTestActivity::class.java).use { scenario ->
                lateinit var activity: ImaFullscreenTestActivity
                scenario.onActivity { activity = it }
                val player = onMain { LuxPlayer() }
                val ui = onMain { LuxUi(player, if (television) LuxUiLayout.Tv else LuxUiLayout.Mobile) }
                val recorder = Recorder()
                val ads = onMain {
                    activity.bind(ui) { surface ->
                        if (!player.isClosed) player.setVideoSurface(surface)
                    }
                    player.setSetting(LuxSettings.ADS_IMA_LOCALE, "en")
                    LuxImaAds(activity, player, activity.adContainer, ui).also { it.listener = recorder }
                }
                try {
                    await({ "The inline player did not lay out" }) {
                        activity.surface != null && activity.layoutMatches(false)
                    }
                    onMain {
                        player.source = server.url(CONTENT)
                        ads.requestAdsFromResponse(inline(server.url(LONG_AD), 8, "skipoffset=\"00:00:02\""))
                        player.play()
                    }
                    await({ "The ad did not start: $recorder" }) {
                        assertTrue(recorder.toString(), recorder.errors.isEmpty())
                        ads.isInAdBreak && LuxImaAdEventType.Started in recorder.events &&
                            visibleAdView(activity) != null
                    }
                    val adView = onMain { checkNotNull(visibleAdView(activity)) }
                    for (fullscreen in listOf(true, false, true)) {
                        val presentation = if (fullscreen) LuxUiPresentation.Fullscreen else LuxUiPresentation.Inline
                        onMain { activity.setFullscreen(fullscreen) }
                        await({ "The ad container did not follow $presentation: $recorder" }) {
                            assertTrue("The ad ended during $presentation: $recorder", ads.isInAdBreak)
                            assertSame("The SDK view left its container", activity.adContainer, adView.parent)
                            activity.layoutMatches(fullscreen) && ui.modes.value.presentation == presentation &&
                                adView.isShown && adView.getGlobalVisibleRect(Rect())
                        }
                    }
                    assertFullscreenSkip(activity, ads, recorder, television, automation ?: instrumentation.uiAutomation)
                    assertContentResumes(Playback(player, ads, recorder))
                } finally {
                    onMain {
                        ads.close()
                        ui.close()
                        player.close()
                    }
                }
            }
        }
    }

    private fun visibleAdView(activity: ImaFullscreenTestActivity): View? =
        (0 until activity.adContainer.childCount)
            .asSequence()
            .map(activity.adContainer::getChildAt)
            .firstOrNull { it.isShown && it.width > 0 && it.height > 0 }

    private fun assertFullscreenSkip(
        activity: ImaFullscreenTestActivity,
        ads: LuxImaAds,
        recorder: Recorder,
        television: Boolean,
        automation: UiAutomation,
    ) {
        await({ "The SDK did not offer Skip: $recorder" }) {
            assertTrue("The ad ended before offering Skip: $recorder", ads.isInAdBreak)
            LuxImaAdEventType.SkippableStateChanged in recorder.events &&
                (!television || activity.adContainer.hasFocus())
        }
        val target = awaitSkipBounds(activity, ads, recorder, automation, television)
        val imaFocus = onMain { activity.adContainer.findFocus() }
        var intercepted = false
        val cover = onMain {
            activity.coverAds { intercepted = true }.also {
                if (television) assertTrue("The overlay canary could not take focus", it.requestFocus())
            }
        }
        await({ "The overlay canary did not lay out" }) { cover.isLaidOut }
        activateSkip(target, television)
        onMain {
            assertTrue("The overlay canary did not receive the input", intercepted)
            assertTrue("The input reached IMA through the overlay: $recorder", ads.isInAdBreak)
            assertEquals(0, recorder.count(LuxImaAdEventType.Skipped))
            activity.viewport.removeView(cover)
            if (television) assertTrue("The IMA control could not regain focus", imaFocus?.requestFocus() == true)
        }
        activateSkip(target, television)
        await({ "Skip did not reach the SDK: $recorder" }) {
            assertTrue(recorder.toString(), recorder.errors.isEmpty())
            assertEquals(recorder.toString(), 0, recorder.count(LuxImaAdEventType.Completed))
            recorder.count(LuxImaAdEventType.Skipped) == 1 && !ads.isInAdBreak
        }
    }

    private fun awaitSkipBounds(
        activity: ImaFullscreenTestActivity,
        ads: LuxImaAds,
        recorder: Recorder,
        automation: UiAutomation,
        television: Boolean,
    ): Rect {
        var target: Rect? = null
        var labels = mutableSetOf<String>()
        val description = { "The SDK Skip button was not visible: viewport=${activity.viewportBounds()} labels=$labels $recorder" }
        await(description, between = {
            labels = mutableSetOf()
            target = if (television) {
                skipBounds(automation.rootInActiveWindow, labels)
            } else {
                automation.windows.firstNotNullOfOrNull { skipBounds(it.root, labels) }
                    ?: skipBounds(automation.rootInActiveWindow, labels)
            }
        }) {
            assertTrue(description(), ads.isInAdBreak)
            target?.let { activity.viewportBounds().contains(it) } == true
        }
        return checkNotNull(target)
    }

    private fun skipBounds(node: AccessibilityNodeInfo?, labels: MutableSet<String>): Rect? {
        if (node == null) return null
        val nodeLabels = listOfNotNull(node.text, node.contentDescription).map { it.toString().trim() }
        labels.addAll(nodeLabels)
        if (node.className == "android.webkit.WebView") labels.add("WebView children=${node.childCount}")
        val matchesSkip = nodeLabels.any(SKIP_LABEL::matches)
        if (matchesSkip && node.isVisibleToUser) {
            val bounds = Rect().also(node::getBoundsInScreen)
            if (!bounds.isEmpty) return bounds
        }
        for (index in 0 until node.childCount) {
            skipBounds(node.getChild(index), labels)?.let { return it }
        }
        return null
    }

    private fun activateSkip(bounds: Rect, television: Boolean) {
        if (television) {
            instrumentation.sendKeyDownUpSync(KeyEvent.KEYCODE_DPAD_CENTER)
            return
        }
        val now = SystemClock.uptimeMillis()
        for (action in listOf(MotionEvent.ACTION_DOWN, MotionEvent.ACTION_UP)) {
            val event = MotionEvent.obtain(now, now, action, bounds.exactCenterX(), bounds.exactCenterY(), 0)
            try {
                event.source = InputDevice.SOURCE_TOUCHSCREEN
                instrumentation.sendPointerSync(event)
            } finally {
                event.recycle()
            }
        }
    }

    @Test
    fun aVmapResponsePlaysItsBreaks() {
        play(
            { server, _ ->
                val ad = inline(server.url(SHORT_AD), 2)
                vmap(ad, "start" to "pre", "00:00:03.000" to "mid")
            },
        ) { playback ->
            val recorder = playback.recorder
            assertEquals(recorder.toString(), 2, recorder.count(LuxImaAdEventType.Completed))
            assertEquals(recorder.toString(), 2, recorder.count(LuxImaAdEventType.BreakEnded))
            assertEquals(2, recorder.unregistrations)
            assertContentResumes(playback)
        }
    }

    @Test
    fun aWrapperResponseResolvesToItsAd() {
        play(
            { server, files ->
                files["/inline.xml"] = inline(server.url(SHORT_AD), 2).toByteArray()
                """
                <VAST version="3.0"><Ad id="wrapper"><Wrapper><AdSystem>Lux</AdSystem>
                <VASTAdTagURI><![CDATA[${server.url("/inline.xml")}]]></VASTAdTagURI>
                <Impression><![CDATA[about:blank]]></Impression><Creatives></Creatives></Wrapper></Ad></VAST>
                """.trimIndent()
            },
        ) { playback ->
            assertEquals(playback.recorder.toString(), 1, playback.recorder.count(LuxImaAdEventType.Completed))
            assertContentResumes(playback)
        }
    }

    @Test
    fun theProviderAsksForNoAdvertisingIdentifier() {
        val context = instrumentation.context
        val requested =
            context.packageManager
                .getPackageInfo(context.packageName, PackageManager.GET_PERMISSIONS)
                .requestedPermissions
                .orEmpty()

        assertFalse("com.google.android.gms.permission.AD_ID" in requested)
        assertFalse("android.permission.ACCESS_ADSERVICES_AD_ID" in requested)
    }
}
