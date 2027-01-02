package cat.lux.core

import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner
import cat.lux.settings.LuxSettings

public class LuxLifecycleObserver(private val player: LuxPlayer) : DefaultLifecycleObserver {
    override fun onStop(owner: LifecycleOwner) {
        player.runOnLooper {
            if (!player.isClosed &&
                !player.getSetting(LuxSettings.PLAYBACK_BACKGROUND_ENABLED) &&
                player.getSetting(LuxSettings.PLAYBACK_LIFECYCLE_PAUSE_ON_STOP)
            ) {
                player.pause()
            }
        }
    }

    override fun onDestroy(owner: LifecycleOwner) {
        owner.lifecycle.removeObserver(this)
        player.runOnLooper { player.close() }
    }
}
