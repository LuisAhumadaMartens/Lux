package cat.lux.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class LuxPlayerDiagnosticsTest {
    private val bindings = FakeBindings()
    private val scheduler = FakeScheduler()

    @Test
    fun aPlayerWithoutSinksAsksForNoDiagnostics() {
        LuxPlayer(bindings, scheduler, false, 16)

        assertNull(bindings.diagnostics)
    }

    @Test
    fun aLogRecordReachesTheSinkOnTheLooper() {
        val records = mutableListOf<LuxLogRecord>()
        LuxPlayer(bindings, scheduler, false, 16, logSink = { records.add(it) })

        bindings.diagnostics!!.log(
            LuxDiagnosticCategory.PLAYER.ordinal,
            LuxLogLevel.WARNING.ordinal,
            "playback path selected".utf8(),
            arrayOf("path".utf8(), "mediacodec".utf8(), "reason".utf8(), "native".utf8()),
        )

        assertTrue(records.isEmpty())
        scheduler.runPosted()
        val record = records.single()
        assertEquals(LuxDiagnosticCategory.PLAYER, record.category)
        assertEquals(LuxLogLevel.WARNING, record.level)
        assertEquals("playback path selected", record.message)
        assertEquals(mapOf("path" to "mediacodec", "reason" to "native"), record.fields)
    }

    @Test
    fun aTraceRecordReachesOnlyTheTraceSink() {
        val records = mutableListOf<LuxTraceRecord>()
        LuxPlayer(bindings, scheduler, false, 16, traceSink = { records.add(it) })

        bindings.diagnostics!!.log(0, 0, "ignored".utf8(), emptyArray())
        bindings.diagnostics!!.trace(
            LuxDiagnosticCategory.BUFFER.ordinal,
            LuxTracePhase.COUNTER.ordinal,
            "buffer.level".utf8(),
            42,
        )
        scheduler.runPosted()

        val record = records.single()
        assertEquals(LuxDiagnosticCategory.BUFFER, record.category)
        assertEquals(LuxTracePhase.COUNTER, record.phase)
        assertEquals("buffer.level", record.name)
        assertEquals(42L, record.value)
    }
}
