package cat.lux.core

public enum class LuxLogLevel {
    VERBOSE,
    DEBUG,
    INFO,
    WARNING,
    ERROR,
}

public enum class LuxDiagnosticCategory {
    NET,
    MANIFEST,
    ABR,
    BUFFER,
    DEMUX,
    DECODE,
    RENDER,
    AUDIO,
    TEXT,
    ADS,
    DRM,
    SETTINGS,
    PLAYER,
    PORT,
}

public enum class LuxTracePhase {
    BEGIN,
    END,
    INSTANT,
    COUNTER,
}

public class LuxLogRecord(
    public val category: LuxDiagnosticCategory,
    public val level: LuxLogLevel,
    public val message: String,
    public val fields: Map<String, String>,
)

public class LuxTraceRecord(
    public val category: LuxDiagnosticCategory,
    public val phase: LuxTracePhase,
    public val name: String,
    public val value: Long,
)

public fun interface LuxLogSink {
    public fun onLog(record: LuxLogRecord)
}

public fun interface LuxTraceSink {
    public fun onTrace(record: LuxTraceRecord)
}

internal class LuxDiagnosticsAdapter(
    private val scheduler: LuxScheduler,
    private val logSink: LuxLogSink?,
    private val traceSink: LuxTraceSink?,
) {
    fun log(category: Int, level: Int, message: ByteArray, fields: Array<ByteArray>) {
        val sink = logSink ?: return
        val record = LuxLogRecord(
            LuxDiagnosticCategory.entries[category],
            LuxLogLevel.entries[level],
            message.text(),
            fields.asList().chunked(2).associate { (name, value) -> name.text() to value.text() },
        )
        scheduler.post { sink.onLog(record) }
    }

    fun trace(category: Int, phase: Int, name: ByteArray, value: Long) {
        val sink = traceSink ?: return
        val record = LuxTraceRecord(
            LuxDiagnosticCategory.entries[category],
            LuxTracePhase.entries[phase],
            name.text(),
            value,
        )
        scheduler.post { sink.onTrace(record) }
    }
}
