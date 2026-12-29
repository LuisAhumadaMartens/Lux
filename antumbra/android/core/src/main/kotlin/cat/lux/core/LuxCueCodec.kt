package cat.lux.core

import cat.lux.LuxAssCuePlacement
import cat.lux.LuxStyledCueFlag
import cat.lux.LuxStyledRunFlag
import cat.lux.LuxTextEmphasisPosition
import cat.lux.LuxTextEmphasisStyle
import cat.lux.LuxTextEmphasisSymbol
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

internal const val CUE_LONG_COUNT = 8
internal const val CUE_DOUBLE_COUNT = 9
internal const val RUN_LONG_COUNT = 13
internal const val RUN_DOUBLE_COUNT = 2

internal class EncodedCue(
    val longs: LongArray,
    val doubles: DoubleArray,
    val runLongs: LongArray,
    val runDoubles: DoubleArray,
    val data: ByteArray,
)

internal object LuxCueCodec {
    fun encode(cue: LuxTextCue): EncodedCue {
        val data = ByteArrayOutputStream()
        fun append(text: String): Long {
            val bytes = text.utf8()
            data.write(bytes, 0, bytes.size)
            return bytes.size.toLong()
        }
        val longs = LongArray(CUE_LONG_COUNT)
        val assignId = LuxStyledCueFlag.AssignId
        val flags = if (cue.id == null) cue.flags + assignId else cue.flags - assignId
        longs[0] = flags.fold(0L) { bits, flag -> bits or flag.value.toLong() }
        longs[1] = cue.id ?: 0
        longs[2] = cue.assPlacement.value.toLong()
        longs[3] = append(cue.region)
        longs[4] = append(cue.alignment)
        longs[5] = append(cue.positionAlignment)
        longs[6] = append(cue.lineAlignment)
        longs[7] = append(cue.rubyAnnotation)
        val doubles =
            doubleArrayOf(
                cue.startTime,
                cue.endTime,
                cue.line,
                cue.position,
                cue.size,
                cue.fadeInSeconds,
                cue.fadeOutSeconds,
                cue.assScriptHeight,
                cue.shearPercent,
            )
        val runLongs = LongArray(cue.runs.size * RUN_LONG_COUNT)
        val runDoubles = DoubleArray(cue.runs.size * RUN_DOUBLE_COUNT)
        cue.runs.forEachIndexed { index, run ->
            val base = index * RUN_LONG_COUNT
            runLongs[base] = run.flags.fold(0L) { bits, flag -> bits or flag.value.toLong() }
            runLongs[base + 1] = run.foregroundArgb.toUInt().toLong()
            runLongs[base + 2] = run.backgroundArgb.toUInt().toLong()
            runLongs[base + 3] = append(run.text)
            runLongs[base + 4] = append(run.voice)
            runLongs[base + 5] = append(run.language)
            runLongs[base + 6] = append(run.fontFamily)
            runLongs[base + 7] = append(run.color)
            runLongs[base + 8] = run.classes.size.toLong()
            runLongs[base + 9] = run.emphasisStyle.value.toLong()
            runLongs[base + 10] = run.emphasisSymbol.value.toLong()
            runLongs[base + 11] = run.emphasisPosition.value.toLong()
            runLongs[base + 12] = run.emphasisArgb.toUInt().toLong()
            run.classes.forEach { name ->
                val bytes = name.utf8()
                val size = ByteBuffer.allocate(Int.SIZE_BYTES).order(ByteOrder.nativeOrder()).putInt(bytes.size)
                data.write(size.array(), 0, Int.SIZE_BYTES)
                data.write(bytes, 0, bytes.size)
            }
            runDoubles[index * RUN_DOUBLE_COUNT] = run.timestamp
            runDoubles[index * RUN_DOUBLE_COUNT + 1] = run.fontSize
        }
        return EncodedCue(longs, doubles, runLongs, runDoubles, data.toByteArray())
    }

    fun decode(encoded: EncodedCue): LuxTextCue {
        val data = ByteBuffer.wrap(encoded.data).order(ByteOrder.nativeOrder())
        fun take(size: Long): String {
            val bytes = ByteArray(size.toInt())
            data.get(bytes)
            return bytes.text()
        }
        val longs = encoded.longs
        val doubles = encoded.doubles
        val region = take(longs[3])
        val alignment = take(longs[4])
        val positionAlignment = take(longs[5])
        val lineAlignment = take(longs[6])
        val rubyAnnotation = take(longs[7])
        val runs =
            List(encoded.runLongs.size / RUN_LONG_COUNT) { index ->
                val base = index * RUN_LONG_COUNT
                val run = encoded.runLongs
                val text = take(run[base + 3])
                val voice = take(run[base + 4])
                val language = take(run[base + 5])
                val fontFamily = take(run[base + 6])
                val color = take(run[base + 7])
                val classes = List(run[base + 8].toInt()) { take(data.int.toLong()) }
                LuxTextRun(
                    text = text,
                    voice = voice,
                    language = language,
                    classes = classes,
                    flags = LuxStyledRunFlag.entries.filter { run[base] and it.value.toLong() != 0L }.toSet(),
                    timestamp = encoded.runDoubles[index * RUN_DOUBLE_COUNT],
                    fontFamily = fontFamily,
                    fontSize = encoded.runDoubles[index * RUN_DOUBLE_COUNT + 1],
                    foregroundArgb = run[base + 1].toInt(),
                    backgroundArgb = run[base + 2].toInt(),
                    color = color,
                    emphasisStyle = LuxTextEmphasisStyle.entries.first { it.value.toLong() == run[base + 9] },
                    emphasisSymbol = LuxTextEmphasisSymbol.entries.first { it.value.toLong() == run[base + 10] },
                    emphasisPosition = LuxTextEmphasisPosition.entries.first { it.value.toLong() == run[base + 11] },
                    emphasisArgb = run[base + 12].toInt(),
                )
            }
        return LuxTextCue(
            startTime = doubles[0],
            endTime = doubles[1],
            runs = runs,
            id = longs[1],
            flags = LuxStyledCueFlag.entries.filter { longs[0] and it.value.toLong() != 0L }.toSet(),
            line = doubles[2],
            position = doubles[3],
            size = doubles[4],
            region = region,
            alignment = alignment,
            positionAlignment = positionAlignment,
            lineAlignment = lineAlignment,
            rubyAnnotation = rubyAnnotation,
            fadeInSeconds = doubles[5],
            fadeOutSeconds = doubles[6],
            assPlacement = LuxAssCuePlacement.entries.first { it.value.toLong() == longs[2] },
            assScriptHeight = doubles[7],
            shearPercent = doubles[8],
        )
    }
}
