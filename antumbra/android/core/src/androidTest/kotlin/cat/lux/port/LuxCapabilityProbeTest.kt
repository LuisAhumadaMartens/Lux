package cat.lux.port

import android.content.Context
import android.hardware.display.DisplayManager
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.os.Build
import android.util.Log
import android.view.Display
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

private object CapabilityNative {
    init {
        System.loadLibrary("lux_android_capability_test")
    }

    external fun create(probe: LuxCapabilityProbe, allowSoftware: Boolean): Long

    external fun query(
        handle: Long,
        codec: ByteArray,
        width: Int,
        height: Int,
        frameRate: Int,
        channels: Int,
    ): Int

    external fun changes(handle: Long): Int

    external fun displayModes(handle: Long): Int

    external fun destroy(handle: Long)
}

private const val TIMED_QUERIES = 1000
private const val CACHED_QUERY_BUDGET_NANOS = 1_000_000L

@RunWith(AndroidJUnit4::class)
class LuxCapabilityProbeTest {
    private val context: Context = InstrumentationRegistry.getInstrumentation().targetContext

    private fun decoders(): List<MediaCodecInfo> =
        MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos.filter {
            !it.isEncoder && (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q || !it.isAlias)
        }

    private fun isSoftware(info: MediaCodecInfo): Boolean =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            info.isSoftwareOnly
        } else {
            val name = info.name.lowercase()
            listOf("omx.google.", "c2.android.", "c2.google.", "omx.ffmpeg.")
                .any { name.startsWith(it) } ||
                (name.startsWith("omx.sec.") && name.contains(".sw.")) ||
                name == "omx.qcom.video.decoder.hevcswvdec"
        }

    private fun platformSupportsSize(mime: String, width: Int, height: Int, software: Boolean): Boolean =
        decoders().any { info ->
            (software || !isSoftware(info)) &&
                info.supportedTypes.any { it.equals(mime, ignoreCase = true) } &&
                info.getCapabilitiesForType(mime).let { capabilities ->
                    !capabilities.isFeatureRequired(
                        MediaCodecInfo.CodecCapabilities.FEATURE_SecurePlayback,
                    ) && capabilities.videoCapabilities.isSizeSupported(width, height)
                }
        }

    private fun <T> withProvider(
        probe: LuxCapabilityProbe = LuxCapabilityProbe(context),
        allowSoftware: Boolean = true,
        block: (Long) -> T,
    ): T {
        val handle = CapabilityNative.create(probe, allowSoftware)
        assertNotEquals(0L, handle)
        try {
            return block(handle)
        } finally {
            CapabilityNative.destroy(handle)
        }
    }

    private fun supported(handle: Long, codec: String, width: Int, height: Int): Boolean {
        val bits =
            CapabilityNative.query(handle, codec.toByteArray(), width, height, 30, 2)
        assertNotEquals(-1, bits)
        return bits and 1 != 0
    }

    @Test
    fun reportListsExactlyThePlatformDecoders() {
        val reported =
            LuxCapabilityProbe(context)
                .describeDecoders()
                .toString(Charsets.UTF_8)
                .lines()
                .filter { it.isNotEmpty() }
                .map { line -> line.split('\t').let { it[0] + " " + it[1] } }
                .sorted()
        val expected =
            decoders()
                .flatMap { info -> info.supportedTypes.map { info.name + " " + it.lowercase() } }
                .sorted()
        assertEquals(expected, reported)
    }

    @Test
    fun videoAnswersMatchThePlatformWithAndWithoutSoftwareDecoders() {
        for (software in listOf(true, false)) {
            withProvider(allowSoftware = software) { handle ->
                assertEquals(
                    platformSupportsSize("video/avc", 320, 240, software),
                    supported(handle, "avc1.42E01E", 320, 240),
                )
                assertEquals(
                    platformSupportsSize("video/avc", 16384, 16384, software),
                    supported(handle, "avc1", 16384, 16384),
                )
            }
        }
    }

    @Test
    fun aacAudioIsSupportedAndRepeatedQueriesAgree() {
        withProvider { handle ->
            val first = CapabilityNative.query(handle, "mp4a.40.2".toByteArray(), 0, 0, 0, 2)
            val second = CapabilityNative.query(handle, "mp4a.40.2".toByteArray(), 0, 0, 0, 2)
            assertNotEquals(-1, first)
            assertNotEquals(0, first and 1)
            assertEquals(first, second)
        }
    }

    @Test
    fun aCachedQueryStaysWithinTheLatencyBudget() {
        withProvider { handle ->
            val codec = "avc1.42E01E".toByteArray()
            val first = CapabilityNative.query(handle, codec, 320, 240, 30, 2)
            assertNotEquals(-1, first)
            val started = System.nanoTime()
            repeat(TIMED_QUERIES) {
                assertEquals(first, CapabilityNative.query(handle, codec, 320, 240, 30, 2))
            }
            val meanNanos = (System.nanoTime() - started) / TIMED_QUERIES
            Log.i("LuxCapability", "cached query mean ${meanNanos} ns")
            assertTrue("cached query took ${meanNanos} ns", meanNanos < CACHED_QUERY_BUDGET_NANOS)
        }
    }

    @Test
    fun deviceReportNamesThisDevice() {
        val report = LuxCapabilityProbe(context).describeDevice().toString(Charsets.UTF_8)
        assertEquals("${Build.VERSION.SDK_INT}\t${Build.MODEL}", report)
    }

    @Test
    fun displayReportMatchesTheDisplayManager() {
        val display =
            (context.getSystemService(Context.DISPLAY_SERVICE) as DisplayManager)
                .getDisplay(Display.DEFAULT_DISPLAY)
        val report = LuxCapabilityProbe(context).describeDisplay()
        assertEquals(display.supportedModes.size, report[1])
        assertArrayEquals(
            display.supportedModes.flatMap { listOf(it.physicalWidth, it.physicalHeight) }
                .toIntArray(),
            report.drop(2).chunked(3).flatMap { listOf(it[0], it[1]) }.toIntArray(),
        )
        withProvider { handle ->
            assertEquals(display.supportedModes.size, CapabilityNative.displayModes(handle))
        }
    }

    @Test
    fun aChangedOutputNotifiesOnceAndAnUnchangedOneDoesNot() {
        var output = "speaker"
        val probe = LuxCapabilityProbe(context) { output }
        withProvider(probe) { handle ->
            probe.checkForChange()
            assertEquals(0, CapabilityNative.changes(handle))
            output = "hdmi"
            probe.checkForChange()
            probe.checkForChange()
            assertEquals(1, CapabilityNative.changes(handle))
        }
        output = "headphones"
        probe.checkForChange()
    }
}
