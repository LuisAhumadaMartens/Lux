package cat.lux.core

public interface LuxSettingValue {
    public val value: String
}

public class LuxSettingKey<T : Any> internal constructor(
    public val name: String,
    private val parse: (String) -> T?,
    private val format: (T) -> String,
) {
    internal fun decode(text: String): T =
        checkNotNull(parse(text)) { "Unexpected value for the setting $name: $text" }

    internal fun encode(value: T): String = format(value)

    override fun toString(): String = name
}

internal fun booleanSetting(name: String): LuxSettingKey<Boolean> =
    LuxSettingKey(name, String::toBooleanStrictOrNull, Boolean::toString)

internal fun longSetting(name: String): LuxSettingKey<Long> =
    LuxSettingKey(name, String::toLongOrNull, Long::toString)

internal fun doubleSetting(name: String): LuxSettingKey<Double> =
    LuxSettingKey(name, String::toDoubleOrNull, Double::toString)

internal fun stringSetting(name: String): LuxSettingKey<String> = LuxSettingKey(name, { it }, { it })

internal fun stringListSetting(name: String): LuxSettingKey<List<String>> =
    LuxSettingKey(
        name,
        { text -> if (text.isEmpty()) emptyList() else text.split(",") },
        { values ->
            require(values.none { it.isEmpty() || ',' in it }) { "A list element must be non-empty without commas" }
            values.joinToString(",")
        },
    )

internal fun <T> enumSetting(name: String, values: List<T>): LuxSettingKey<T>
    where T : Enum<T>, T : LuxSettingValue =
    LuxSettingKey(name, { text -> values.firstOrNull { it.value == text } }, { it.value })
