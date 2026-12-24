package cat.lux.core

import cat.lux.LuxAbortEvent
import cat.lux.LuxAudioTrackAddEvent
import cat.lux.LuxAudioTrackRemoveEvent
import cat.lux.LuxAudioTracksChangeEvent
import cat.lux.LuxCanPlayEvent
import cat.lux.LuxCanPlayThroughEvent
import cat.lux.LuxDrmSessionUpdateEvent
import cat.lux.LuxDurationChangeEvent
import cat.lux.LuxEmptiedEvent
import cat.lux.LuxEndedEvent
import cat.lux.LuxErrorEvent
import cat.lux.LuxEvent
import cat.lux.LuxEventType
import cat.lux.LuxKeyStatusChangeEvent
import cat.lux.LuxLiveEdgeChangeEvent
import cat.lux.LuxLoadStartEvent
import cat.lux.LuxLoadedDataEvent
import cat.lux.LuxLoadedMetadataEvent
import cat.lux.LuxPauseEvent
import cat.lux.LuxPlayEvent
import cat.lux.LuxPlayingEvent
import cat.lux.LuxProgressEvent
import cat.lux.LuxRateChangeEvent
import cat.lux.LuxResizeEvent
import cat.lux.LuxSeekedEvent
import cat.lux.LuxSeekingEvent
import cat.lux.LuxStalledEvent
import cat.lux.LuxSuspendEvent
import cat.lux.LuxTextTrackAddEvent
import cat.lux.LuxTextTrackRemoveEvent
import cat.lux.LuxTextTracksChangeEvent
import cat.lux.LuxTimeUpdateEvent
import cat.lux.LuxVideoTrackAddEvent
import cat.lux.LuxVideoTrackRemoveEvent
import cat.lux.LuxVideoTracksChangeEvent
import cat.lux.LuxVolumeChangeEvent
import cat.lux.LuxWaitingEvent
import cat.lux.LuxWarningEvent

internal object LuxEvents {
    private val types: Map<UInt, LuxEventType> = LuxEventType.entries.associateBy { it.value }

    fun type(value: Int): LuxEventType? = types[value.toUInt()]

    fun create(
        type: LuxEventType,
        sequence: ULong,
        currentTime: Double,
        duration: Double,
        errorCode: UInt,
    ): LuxEvent =
        when (type) {
            LuxEventType.LoadStart -> LuxLoadStartEvent(sequence, currentTime, duration)
            LuxEventType.Progress -> LuxProgressEvent(sequence, currentTime, duration)
            LuxEventType.Suspend -> LuxSuspendEvent(sequence, currentTime, duration)
            LuxEventType.Abort -> LuxAbortEvent(sequence, currentTime, duration)
            LuxEventType.Error -> LuxErrorEvent(sequence, currentTime, duration, errorCode)
            LuxEventType.Emptied -> LuxEmptiedEvent(sequence, currentTime, duration)
            LuxEventType.Stalled -> LuxStalledEvent(sequence, currentTime, duration)
            LuxEventType.LoadedMetadata -> LuxLoadedMetadataEvent(sequence, currentTime, duration)
            LuxEventType.LoadedData -> LuxLoadedDataEvent(sequence, currentTime, duration)
            LuxEventType.CanPlay -> LuxCanPlayEvent(sequence, currentTime, duration)
            LuxEventType.CanPlayThrough -> LuxCanPlayThroughEvent(sequence, currentTime, duration)
            LuxEventType.Playing -> LuxPlayingEvent(sequence, currentTime, duration)
            LuxEventType.Waiting -> LuxWaitingEvent(sequence, currentTime, duration)
            LuxEventType.Seeking -> LuxSeekingEvent(sequence, currentTime, duration)
            LuxEventType.Seeked -> LuxSeekedEvent(sequence, currentTime, duration)
            LuxEventType.Ended -> LuxEndedEvent(sequence, currentTime, duration)
            LuxEventType.DurationChange -> LuxDurationChangeEvent(sequence, currentTime, duration)
            LuxEventType.TimeUpdate -> LuxTimeUpdateEvent(sequence, currentTime, duration)
            LuxEventType.Play -> LuxPlayEvent(sequence, currentTime, duration)
            LuxEventType.Pause -> LuxPauseEvent(sequence, currentTime, duration)
            LuxEventType.RateChange -> LuxRateChangeEvent(sequence, currentTime, duration)
            LuxEventType.Resize -> LuxResizeEvent(sequence, currentTime, duration)
            LuxEventType.VolumeChange -> LuxVolumeChangeEvent(sequence, currentTime, duration)
            LuxEventType.Warning -> LuxWarningEvent(sequence, currentTime, duration, errorCode)
            LuxEventType.LiveEdgeChange -> LuxLiveEdgeChangeEvent(sequence, currentTime, duration)
            LuxEventType.AudioTrackAdd -> LuxAudioTrackAddEvent(sequence, currentTime, duration)
            LuxEventType.AudioTrackRemove -> LuxAudioTrackRemoveEvent(sequence, currentTime, duration)
            LuxEventType.AudioTracksChange -> LuxAudioTracksChangeEvent(sequence, currentTime, duration)
            LuxEventType.VideoTrackAdd -> LuxVideoTrackAddEvent(sequence, currentTime, duration)
            LuxEventType.VideoTrackRemove -> LuxVideoTrackRemoveEvent(sequence, currentTime, duration)
            LuxEventType.VideoTracksChange -> LuxVideoTracksChangeEvent(sequence, currentTime, duration)
            LuxEventType.TextTrackAdd -> LuxTextTrackAddEvent(sequence, currentTime, duration)
            LuxEventType.TextTrackRemove -> LuxTextTrackRemoveEvent(sequence, currentTime, duration)
            LuxEventType.TextTracksChange -> LuxTextTracksChangeEvent(sequence, currentTime, duration)
            LuxEventType.KeyStatusChange -> LuxKeyStatusChangeEvent(sequence, currentTime, duration)
            LuxEventType.DrmSessionUpdate -> LuxDrmSessionUpdateEvent(sequence, currentTime, duration)
        }
}
