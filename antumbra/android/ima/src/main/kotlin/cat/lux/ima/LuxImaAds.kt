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
    internal constructor(
        private val player: LuxPlayer,
        private val ui: LuxUi?,
        private val createSdkSession: (ImaAdPlayer) -> Pair<AdDisplayContainer, AdsLoader>,
    ) : AutoCloseable {
        @JvmOverloads
        public constructor(
            context: Context,
            player: LuxPlayer,
            container: ViewGroup,
            ui: LuxUi? = null,
        ) : this(player, ui, { newSdkSession(context.applicationContext, player, container, it) })

        private class Obstruction(val view: View, val purpose: LuxImaObstructionPurpose, val reason: String)

        private class Session(
            val displayContainer: AdDisplayContainer,
            val loader: AdsLoader,
            val loadGeneration: Long,
            val adPlayer: ImaAdPlayer,
        ) {
            var manager: AdsManager? = null
            var contentCompleteSent = false
            var inBreak = false
            var breaks = emptyList<LuxClientSideAdBreak>()
        }

        private val handler = Handler(Looper.getMainLooper())
        private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
        private val obstructions = mutableListOf<Obstruction>()
        private var session: Session? = null
        private var requestVersion = 0L
        private var closed = false

        public var listener: LuxImaAdsListener? = null

        public val isInAdBreak: Boolean
            get() = session?.let { it.inBreak && isCurrent(it) } == true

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
                            LuxUiEffect.AdPause -> session?.takeIf(::isCurrent)?.manager?.pause()
                            LuxUiEffect.AdResume -> session?.takeIf(::isCurrent)?.manager?.resume()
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
            if (current != null && current.inBreak && isCurrent(current)) register(current, obstruction)
        }

        public fun removeAllFriendlyObstructions() {
            checkThread()
            obstructions.clear()
            session?.displayContainer?.unregisterAllFriendlyObstructions()
        }

        override fun close() {
            checkThread()
            if (closed) return
            closed = true
            requestVersion++
            try {
                destroySession()
            } finally {
                scope.cancel()
                handler.removeCallbacksAndMessages(null)
                obstructions.clear()
                listener = null
            }
        }

        private fun request(describe: (AdsRequest) -> Unit) {
            checkThread()
            check(!closed) { "The LuxImaAds is closed" }
            val version = ++requestVersion
            val generation = player.loadGeneration
            destroySession()
            if (closed || requestVersion != version || !ownsLoad(generation)) return
            if (!player.getSetting(LuxSettings.ADS_ENABLED)) return
            val adPlayer = ImaAdPlayer(
                LuxPlayerPipeline(player, generation),
                { task -> handler.postDelayed({ task() }, POLL_INTERVAL_MILLIS) },
                ::breakIdFor,
            )
            val (displayContainer, loader) = createSdkSession(adPlayer)
            val started = Session(displayContainer, loader, generation, adPlayer)
            session = started
            loader.addAdErrorListener { if (isCurrent(started)) fail(started, it) }
            loader.addAdsLoadedListener { loaded ->
                val manager = loaded.adsManager
                if (manager != null) {
                    if (isCurrent(started)) manage(started, manager) else manager.destroy()
                }
            }
            val factory = ImaSdkFactory.getInstance()
            val request = factory.createAdsRequest()
            describe(request)
            request.setContentProgressProvider(ContentProgressProvider { contentProgress(started) })
            request.setVastLoadTimeout(player.getSetting(LuxSettings.ADS_VAST_REQUEST_TIMEOUT_MS).toFloat())
            loader.requestAds(request)
        }

        private fun manage(current: Session, manager: AdsManager) {
            current.manager = manager
            manager.addAdErrorListener { if (isCurrent(current)) fail(current, it) }
            manager.addAdEventListener { if (isCurrent(current)) handle(current, manager, it) }
            val rendering = ImaSdkFactory.getInstance().createAdsRenderingSettings()
            rendering.setEnablePreloading(player.getSetting(LuxSettings.ADS_PRELOAD_ENABLED))
            rendering.setLoadVideoTimeout(player.getSetting(LuxSettings.ADS_IMA_LOAD_VIDEO_TIMEOUT_MS).toInt())
            rendering.setMimeTypes(MIME_TYPES)
            rendering.setFocusSkipButtonWhenAvailable(true)
            val bitrate = player.getSetting(LuxSettings.ADS_MEDIA_MAX_BITRATE_KBPS)
            if (bitrate > 0) rendering.setBitrateKbps(bitrate.toInt())
            manager.init(rendering)
            if (!isCurrent(current)) return
            current.breaks = imaBreaks(manager.adCuePoints)
            player.setClientSideAdBreaks(current.breaks)
            if (isCurrent(current) && player.ended) completeContent()
        }

        private fun handle(current: Session, manager: AdsManager, event: AdEvent) {
            val facts = factsOf(event)
            when (event.type) {
                AdEvent.AdEventType.LOADED -> {
                    emit(current, LuxImaAdEventType.Loaded, facts)
                    if (isCurrent(current)) manager.start()
                }
                AdEvent.AdEventType.CONTENT_PAUSE_REQUESTED -> startBreak(current, facts)
                AdEvent.AdEventType.CONTENT_RESUME_REQUESTED -> endBreak(current)
                AdEvent.AdEventType.STARTED -> {
                    report(LuxUiAdEvent.AdStart, facts)
                    emit(current, LuxImaAdEventType.Started, facts)
                }
                AdEvent.AdEventType.AD_PROGRESS -> report(LuxUiAdEvent.Progress, facts)
                AdEvent.AdEventType.SKIPPABLE_STATE_CHANGED -> {
                    report(LuxUiAdEvent.SkippableStateChange, facts)
                    emit(current, LuxImaAdEventType.SkippableStateChanged, facts)
                }
                AdEvent.AdEventType.PAUSED -> {
                    report(LuxUiAdEvent.Pause, facts)
                    emit(current, LuxImaAdEventType.Paused, facts)
                }
                AdEvent.AdEventType.RESUMED -> {
                    report(LuxUiAdEvent.Resume, facts)
                    emit(current, LuxImaAdEventType.Resumed, facts)
                }
                AdEvent.AdEventType.FIRST_QUARTILE -> emit(current, LuxImaAdEventType.FirstQuartile, facts)
                AdEvent.AdEventType.MIDPOINT -> emit(current, LuxImaAdEventType.Midpoint, facts)
                AdEvent.AdEventType.THIRD_QUARTILE -> emit(current, LuxImaAdEventType.ThirdQuartile, facts)
                AdEvent.AdEventType.CLICKED -> emit(current, LuxImaAdEventType.Clicked, facts)
                AdEvent.AdEventType.SKIPPED -> emit(current, LuxImaAdEventType.Skipped, facts)
                AdEvent.AdEventType.COMPLETED -> emit(current, LuxImaAdEventType.Completed, facts)
                AdEvent.AdEventType.ALL_ADS_COMPLETED -> {
                    destroySession { emit(LuxImaAdEventType.AllAdsCompleted, facts) }
                }
                else -> Unit
            }
        }

        private fun startBreak(current: Session, facts: ImaAdFacts) {
            if (current.inBreak) return
            current.inBreak = true
            obstructions.forEach { register(current, it) }
            listener?.onObstructionsRegistered(obstructions.size)
            if (!isCurrent(current) || !current.inBreak) return
            report(LuxUiAdEvent.BreakStart, facts)
            if (isCurrent(current) && current.inBreak) emit(LuxImaAdEventType.BreakStarted, facts)
        }

        private fun endBreak(current: Session) {
            if (releaseBreak(current) && isCurrent(current)) announceBreakEnd { isCurrent(current) && !current.inBreak }
        }

        private fun releaseBreak(current: Session): Boolean {
            val wasInBreak = current.inBreak
            current.inBreak = false
            if (wasInBreak) current.displayContainer.unregisterAllFriendlyObstructions()
            current.adPlayer.endBreak()
            return wasInBreak
        }

        private fun announceBreakEnd(stillEnded: () -> Boolean) {
            report(LuxUiAdEvent.BreakEnd, ImaAdFacts())
            if (!stillEnded()) return
            listener?.onObstructionsUnregistered()
            if (stillEnded()) emit(LuxImaAdEventType.BreakEnded, ImaAdFacts())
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
            if (current.manager == null) {
                destroySession { listener?.onAdError(code, message) }
            } else {
                endBreak(current)
                if (isCurrent(current)) listener?.onAdError(code, message)
            }
        }

        private fun ownsLoad(generation: Long): Boolean =
            !player.isClosed && player.loadGeneration == generation

        private fun isCurrent(current: Session): Boolean =
            !closed && session === current && ownsLoad(current.loadGeneration)

        private fun dropStaleSession() {
            val current = session ?: return
            if (!isCurrent(current)) destroySession()
        }

        private fun destroySession(onRetired: () -> Unit = {}) {
            val version = requestVersion
            val generation = player.loadGeneration
            val stillRetired = { session == null && requestVersion == version && player.loadGeneration == generation }
            val current = session ?: return
            session = null
            val endedBreak = releaseBreak(current)
            current.adPlayer.release()
            current.manager?.destroy()
            current.loader.release()
            current.displayContainer.destroy()
            if (stillRetired() && ownsLoad(current.loadGeneration)) player.setClientSideAdBreaks(emptyList())
            if (endedBreak && stillRetired()) announceBreakEnd(stillRetired)
            if (stillRetired()) onRetired()
        }

        private fun completeContent() {
            val current = session ?: return
            if (!isCurrent(current) || current.manager == null || current.contentCompleteSent) return
            current.contentCompleteSent = true
            current.loader.contentComplete()
        }

        private fun contentProgress(current: Session): VideoProgressUpdate {
            if (!isCurrent(current) || current.inBreak || player.seeking) return VideoProgressUpdate.VIDEO_TIME_NOT_READY
            val duration = player.duration
            if (duration.isNaN() || duration <= 0.0) return VideoProgressUpdate.VIDEO_TIME_NOT_READY
            val total = if (duration.isFinite()) millisOf(duration) else UNKNOWN_DURATION
            return VideoProgressUpdate(millisOf(player.currentTime), total)
        }

        private fun breakIdFor(pod: AdPodInfo?): String =
            if (pod == null) "ima-pod" else imaBreakId(session?.breaks.orEmpty(), pod.timeOffset, pod.podIndex)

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

        private fun emit(current: Session, type: LuxImaAdEventType, facts: ImaAdFacts) {
            if (isCurrent(current)) emit(type, facts)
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
            private fun newSdkSession(
                context: Context,
                player: LuxPlayer,
                container: ViewGroup,
                adPlayer: ImaAdPlayer,
            ): Pair<AdDisplayContainer, AdsLoader> {
                val factory = ImaSdkFactory.getInstance()
                val settings = factory.createImaSdkSettings()
                player.getSetting(LuxSettings.ADS_IMA_LOCALE).takeIf { it.isNotEmpty() }?.let { settings.setLanguage(it) }
                player.getSetting(LuxSettings.ADS_IMA_PPID).takeIf { it.isNotEmpty() }?.let { settings.setPpid(it) }
                settings.setMaxRedirects(player.getSetting(LuxSettings.ADS_IMA_MAX_REDIRECTS).toInt())
                settings.setDebugMode(player.getSetting(LuxSettings.ADS_IMA_DEBUG_ENABLED))
                val displayContainer = ImaSdkFactory.createAdDisplayContainer(container, adPlayer)
                return displayContainer to factory.createAdsLoader(context, settings, displayContainer)
            }

            private const val POLL_INTERVAL_MILLIS = 200L
            private const val UNKNOWN_DURATION = -1L
            private val REASON = Regex("[A-Za-z0-9 ]{1,50}")
            private val MIME_TYPES =
                listOf("video/mp4", "video/webm", "application/x-mpegURL", "application/dash+xml")
        }
    }
