package cat.lux.core;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import android.app.Instrumentation;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;
import cat.lux.LuxEventType;
import cat.lux.testing.LuxMediaServer;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Collections;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.FutureTask;
import org.junit.Test;
import org.junit.runner.RunWith;

@RunWith(AndroidJUnit4.class)
public final class JavaPlaybackTest {
    @Test
    public void playsAnAudioStreamFromJava() throws Exception {
        Instrumentation instrumentation = InstrumentationRegistry.getInstrumentation();
        String path = "/audio.m4a";
        byte[] audio = readAudioFixture(instrumentation);
        try (LuxMediaServer server = new LuxMediaServer(Collections.singletonMap(path, audio))) {
            FutureTask<LuxPlayer> createPlayer = new FutureTask<>(() -> new LuxPlayer());
            instrumentation.runOnMainSync(createPlayer);
            LuxPlayer player = createPlayer.get();
            CompletableFuture<LuxQueueEntry.Event> completion = new CompletableFuture<>();
            try {
                FutureTask<Void> startPlayback = new FutureTask<>(() -> {
                    player.setListener(entry -> {
                        if (entry instanceof LuxQueueEntry.Event event) {
                            LuxEventType type = event.getEvent().getType();
                            if (type == LuxEventType.Ended || type == LuxEventType.Error) {
                                completion.complete(event);
                            }
                        }
                    });
                    player.setSource(server.url(path));
                    player.play();
                    return null;
                });
                instrumentation.runOnMainSync(startPlayback);
                startPlayback.get();

                LuxQueueEntry.Event result = completion.get(30, TimeUnit.SECONDS);
                assertEquals(result.getDetail(), LuxEventType.Ended, result.getEvent().getType());
                assertTrue("The playback clock did not advance", result.getEvent().getCurrentTime() > 0);
            } finally {
                instrumentation.runOnMainSync(player::close);
            }
        }
    }

    private static byte[] readAudioFixture(Instrumentation instrumentation) throws IOException {
        try (InputStream input = instrumentation.getContext().getAssets().open("aac_lc.m4a")) {
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            byte[] buffer = new byte[4096];
            int count;
            while ((count = input.read(buffer)) != -1) {
                bytes.write(buffer, 0, count);
            }
            return bytes.toByteArray();
        }
    }
}
