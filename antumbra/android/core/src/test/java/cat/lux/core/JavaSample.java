package cat.lux.core;

import cat.lux.LuxEventType;
import cat.lux.settings.LuxSettings;
import java.util.ArrayList;
import java.util.List;

final class JavaSample {
    private JavaSample() {}

    static List<LuxEventType> start(LuxPlayer player, String source) {
        List<LuxEventType> seen = new ArrayList<>();
        player.setListener(
                entry -> {
                    if (entry instanceof LuxQueueEntry.Event) {
                        seen.add(((LuxQueueEntry.Event) entry).getEvent().getType());
                    }
                });
        player.setSetting(LuxSettings.PLAYBACK_LIFECYCLE_PAUSE_ON_STOP, false);
        player.setSource(source);
        player.load();
        player.play();
        return seen;
    }

    static LuxLifecycleObserver observer(LuxPlayer player) {
        return new LuxLifecycleObserver(player);
    }
}
