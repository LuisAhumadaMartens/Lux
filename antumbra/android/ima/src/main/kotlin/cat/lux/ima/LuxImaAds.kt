package cat.lux.ima

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.view.View
import android.view.ViewGroup
import cat.lux.LuxEventType
import cat.lux.LuxUiAdEvent
import cat.lux.LuxUiEffect
import cat.lux.core.LuxClientSideAdBreak
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxUi
import cat.lux.settings.LuxSettings
import com.google.ads.interactivemedia.v3.api.AdDisplayContainer
import com.google.ads.interactivemedia.v3.api.AdErrorEvent
import com.google.ads.interactivemedia.v3.api.AdEvent
import com.google.ads.interactivemedia.v3.api.AdPodInfo
import com.google.ads.interactivemedia.v3.api.AdsLoader
import com.google.ads.interactivemedia.v3.api.AdsManager
import com.google.ads.interactivemedia.v3.api.AdsRequest
import com.google.ads.interactivemedia.v3.api.FriendlyObstruction
import com.google.ads.interactivemedia.v3.api.FriendlyObstructionPurpose
import com.google.ads.interactivemedia.v3.api.ImaSdkFactory
import com.google.ads.interactivemedia.v3.api.player.ContentProgressProvider
import com.google.ads.interactivemedia.v3.api.player.VideoProgressUpdate
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch

public class LuxImaAds
    @JvmOverloads
    constructor(
        context: Context,
        private val player: LuxPlayer,
        private val container: ViewGroup,
        private val ui: LuxUi? = null,
    ) : AutoCloseable {
        private class Obstruction(val view: View, val purpose: LuxImaObstructionPurpose, val reason: String)

        private class Session(
            val displayContainer: AdDisplayContainer,
            val loader: AdsLoader,
            val source: String,
        ) {
            var manager: AdsManager? = null
            var contentCompleteSent = false
        }

        private val applicationContext = context.applicationContext
        private val handler = Handler(Looper.getMainLooper())
        private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
        private val obstructions = mutableListOf<Obstruction>()
        private var breaks = emptyList<LuxClientSideAdBreak>()
        private var session: Session? = null
        private var closed = false

        private val adPlayer =
            ImaAdPlayer(
                LuxPlayerPipeline(player),
                { task -> handler.postDelayed({ task() }, POLL_INTERVAL_MILLIS) },
                ::breakIdFor,
            )

        public var listener: LuxImaAdsListener? = null

        public var isInAdBreak: Boolean = false
            private set

        init {
            checkThread()
            scope.launch {
                player.events.collect {
                    when (it.event.type) {
                        LuxEventType.Ended -> completeContent()
                        LuxEventType.LoadStart -> dropStaleSession()
                        else -> Unit
                    }
                }
            }
            ui?.let { bound ->
                scope.launch {
                    bound.effects.collect {
                        when (it.kind) {
                            LuxUiEffect.SkipAd -> session?.manager?.skip()
                            LuxUiEffect.AdPause -> session?.manager?.pause()
                            LuxUiEffect.AdResume -> session?.manager?.resume()
                            else -> Unit
                        }
                    }
                }
            }
        }

        public fun requestAds(adTagUrl: String) {
            request { it.setAdTagUrl(adTagUrl) }
        }

        public fun requestAdsFromResponse(adsResponse: String) {
            request { it.setAdsResponse(adsResponse) }
        }

        public fun addFriendlyObstruction(view: View, purpose: LuxImaObstructionPurpose, reason: String) {
            checkThread()
            require(REASON.matches(reason)) { "The reason must be 1 to 50 letters, digits or spaces" }
            val obstruction = Obstruction(view, purpose, reason)
            obstructions.add(obstruction)
            val current = session
            if (isInAdBreak && current != null) register(current, obstruction)
        }

        public fun removeAllFriendlyObstructions() {
            checkThread()
            obstructions.clear()
            session?.displayContainer?.unregisterAllFriendlyObstructions()
        }

        public fun skip() {
            checkThread()
            session?.manager?.skip()
        }

        override fun close() {
            checkThread()
            if (closed) return
            destroySession()
            closed = true
            scope.cancel()
            handler.removeCallbacksAndMessages(null)
            obstructions.clear()
            listener = null
        }

        private fun request(describe: (AdsRequest) -> Unit) {
            checkThread()
            check(!closed) { "The LuxImaAds is closed" }
            destroySession()
            if (!player.getSetting(LuxSettings.ADS_ENABLED)) return
            val factory = ImaSdkFactory.getInstance()
            val settings = factory.createImaSdkSettings()
            player.getSetting(LuxSettings.ADS_IMA_LOCALE).takeIf { it.isNotEmpty() }?.let { settings.setLanguage(it) }
            player.getSetting(LuxSettings.ADS_IMA_PPID).takeIf { it.isNotEmpty() }?.let { settings.setPpid(it) }
            settings.setMaxRedirects(player.getSetting(LuxSettings.ADS_IMA_MAX_REDIRECTS).toInt())
            settings.setDebugMode(player.getSetting(LuxSettings.ADS_IMA_DEBUG_ENABLED))
            val displayContainer = ImaSdkFactory.createAdDisplayContainer(container, adPlayer)
            val loader = factory.createAdsLoader(applicationContext, settings, displayContainer)
            val started = Session(displayContainer, loader, player.source)
            session = started
            loader.addAdErrorListener { if (session === started) fail(started, it) }
            loader.addAdsLoadedListener { loaded ->
                val manager = loaded.adsManager
                if (session === started && manager != null) manage(started, manager)
            }
            val request = factory.createAdsRequest()
            describe(request)
            request.setContentProgressProvider(ContentProgressProvider { contentProgress() })
            request.setVastLoadTimeout(player.getSetting(LuxSettings.ADS_VAST_REQUEST_TIMEOUT_MS).toFloat())
            loader.requestAds(request)
        }

        private fun manage(current: Session, manager: AdsManager) {
            current.manager = manager
            manager.addAdErrorListener { if (session === current) fail(current, it) }
            manager.addAdEventListener { if (session === current) handle(current, manager, it) }
            val rendering = ImaSdkFactory.getInstance().createAdsRenderingSettings()
            rendering.setEnablePreloading(player.getSetting(LuxSettings.ADS_PRELOAD_ENABLED))
            rendering.setLoadVideoTimeout(player.getSetting(LuxSettings.ADS_IMA_LOAD_VIDEO_TIMEOUT_MS).toInt())
            rendering.setMimeTypes(MIME_TYPES)
            rendering.setFocusSkipButtonWhenAvailable(true)
            val bitrate = player.getSetting(LuxSettings.ADS_MEDIA_MAX_BITRATE_KBPS)
            if (bitrate > 0) rendering.setBitrateKbps(bitrate.toInt())
            manager.init(rendering)
            breaks = imaBreaks(manager.adCuePoints)
            if (!player.isClosed) player.setClientSideAdBreaks(breaks)
            if (!player.isClosed && player.ended) completeContent()
        }

        private fun handle(current: Session, manager: AdsManager, event: AdEvent) {
            val facts = factsOf(event)
            when (event.type) {
                AdEvent.AdEventType.LOADED -> {
                    emit(LuxImaAdEventType.Loaded, facts)
                    manager.start()
                }
                AdEvent.AdEventType.CONTENT_PAUSE_REQUESTED -> startBreak(current, facts)
                AdEvent.AdEventType.CONTENT_RESUME_REQUESTED -> endBreak(current)
                AdEvent.AdEventType.STARTED -> {
                    report(LuxUiAdEvent.AdStart, facts)
                    emit(LuxImaAdEventType.Started, facts)
                }
                AdEvent.AdEventType.AD_PROGRESS -> report(LuxUiAdEvent.Progress, facts)
                AdEvent.AdEventType.SKIPPABLE_STATE_CHANGED -> {
                    report(LuxUiAdEvent.SkippableStateChange, facts)
                    emit(LuxImaAdEventType.SkippableStateChanged, facts)
                }
                AdEvent.AdEventType.PAUSED -> {
                    report(LuxUiAdEvent.Pause, facts)
                    emit(LuxImaAdEventType.Paused, facts)
                }
                AdEvent.AdEventType.RESUMED -> {
                    report(LuxUiAdEvent.Resume, facts)
                    emit(LuxImaAdEventType.Resumed, facts)
                }
                AdEvent.AdEventType.FIRST_QUARTILE -> emit(LuxImaAdEventType.FirstQuartile, facts)
                AdEvent.AdEventType.MIDPOINT -> emit(LuxImaAdEventType.Midpoint, facts)
                AdEvent.AdEventType.THIRD_QUARTILE -> emit(LuxImaAdEventType.ThirdQuartile, facts)
                AdEvent.AdEventType.CLICKED -> emit(LuxImaAdEventType.Clicked, facts)
                AdEvent.AdEventType.SKIPPED -> emit(LuxImaAdEventType.Skipped, facts)
                AdEvent.AdEventType.COMPLETED -> emit(LuxImaAdEventType.Completed, facts)
                AdEvent.AdEventType.ALL_ADS_COMPLETED -> {
                    destroySession()
                    emit(LuxImaAdEventType.AllAdsCompleted, facts)
                }
                else -> Unit
            }
        }

        private fun startBreak(current: Session, facts: ImaAdFacts) {
            if (isInAdBreak) return
            isInAdBreak = true
            obstructions.forEach { register(current, it) }
            listener?.onObstructionsRegistered(obstructions.size)
            report(LuxUiAdEvent.BreakStart, facts)
            emit(LuxImaAdEventType.BreakStarted, facts)
        }

        private fun endBreak(current: Session) {
            if (releaseBreak(current)) announceBreakEnd()
        }

        private fun releaseBreak(current: Session): Boolean {
            adPlayer.endBreak()
            if (!isInAdBreak) return false
            isInAdBreak = false
            current.displayContainer.unregisterAllFriendlyObstructions()
            return true
        }

        private fun announceBreakEnd() {
            report(LuxUiAdEvent.BreakEnd, ImaAdFacts())
            listener?.onObstructionsUnregistered()
            emit(LuxImaAdEventType.BreakEnded, ImaAdFacts())
        }

        private fun register(current: Session, obstruction: Obstruction) {
            val friendly: FriendlyObstruction =
                ImaSdkFactory.getInstance().createFriendlyObstruction(
                    obstruction.view,
                    purposeOf(obstruction.purpose),
                    obstruction.reason,
                )
            current.displayContainer.registerFriendlyObstruction(friendly)
        }

        private fun fail(current: Session, event: AdErrorEvent) {
            val error = event.error
            val code = error.errorCodeNumber
            val message = error.message.orEmpty()
            if (current.manager == null) destroySession() else endBreak(current)
            listener?.onAdError(code, message)
        }

        private fun dropStaleSession() {
            val current = session ?: return
            if (!player.isClosed && current.source.isNotEmpty() && player.source != current.source) destroySession()
        }

        private fun destroySession() {
            val current = session ?: return
            session = null
            val endedBreak = releaseBreak(current)
            current.manager?.destroy()
            current.loader.release()
            current.displayContainer.destroy()
            adPlayer.release()
            breaks = emptyList()
            if (!player.isClosed) player.setClientSideAdBreaks(breaks)
            if (endedBreak) announceBreakEnd()
        }

        private fun completeContent() {
            val current = session ?: return
            if (current.manager == null || current.contentCompleteSent) return
            current.contentCompleteSent = true
            current.loader.contentComplete()
        }

        private fun contentProgress(): VideoProgressUpdate {
            if (player.isClosed || isInAdBreak || player.seeking) return VideoProgressUpdate.VIDEO_TIME_NOT_READY
            val duration = player.duration
            if (duration.isNaN() || duration <= 0.0) return VideoProgressUpdate.VIDEO_TIME_NOT_READY
            val total = if (duration.isFinite()) millisOf(duration) else UNKNOWN_DURATION
            return VideoProgressUpdate(millisOf(player.currentTime), total)
        }

        private fun breakIdFor(pod: AdPodInfo?): String =
            if (pod == null) "ima-pod" else imaBreakId(breaks, pod.timeOffset, pod.podIndex)

        private fun factsOf(event: AdEvent): ImaAdFacts {
            val ad = event.ad ?: return ImaAdFacts()
            val progress = if (player.isClosed) null else player.linearAd
            return ImaAdFacts(
                adPosition = ad.adPodInfo.adPosition,
                totalAds = ad.adPodInfo.totalAds,
                skippable = ad.isSkippable,
                skipOffsetSeconds = ad.skipTimeOffset,
                positionSeconds = progress?.position ?: Double.NaN,
            )
        }

        private fun report(type: LuxUiAdEvent, facts: ImaAdFacts) {
            val bound = ui ?: return
            if (!bound.isClosed) bound.reportAdEvent(imaUiEvent(type, facts))
        }

        private fun emit(type: LuxImaAdEventType, facts: ImaAdFacts) {
            listener?.onAdEvent(LuxImaAdEvent(type, facts.adPosition, facts.totalAds))
        }

        private fun purposeOf(purpose: LuxImaObstructionPurpose): FriendlyObstructionPurpose =
            when (purpose) {
                LuxImaObstructionPurpose.VideoControls -> FriendlyObstructionPurpose.VIDEO_CONTROLS
                LuxImaObstructionPurpose.CloseAd -> FriendlyObstructionPurpose.CLOSE_AD
                LuxImaObstructionPurpose.NotVisible -> FriendlyObstructionPurpose.NOT_VISIBLE
                LuxImaObstructionPurpose.Other -> FriendlyObstructionPurpose.OTHER
            }

        private fun checkThread() {
            check(Looper.myLooper() == Looper.getMainLooper()) { "LuxImaAds runs on the main thread" }
        }

        private companion object {
            private const val POLL_INTERVAL_MILLIS = 200L
            private const val UNKNOWN_DURATION = -1L
            private val REASON = Regex("[A-Za-z0-9 ]{1,50}")
            private val MIME_TYPES =
                listOf("video/mp4", "video/webm", "application/x-mpegURL", "application/dash+xml")
        }
    }
