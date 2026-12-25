package cat.lux.core

internal class LuxUiJson private constructor(private val text: String) {
    private var at = 0
    private var depth = 0

    private fun document(): Any? {
        val value = value()
        skipSpace()
        require(at == text.length) { fault("trailing data") }
        return value
    }

    private fun value(): Any? {
        skipSpace()
        require(at < text.length) { fault("missing value") }
        return when (text[at]) {
            '{' -> nested { members() }
            '[' -> nested { elements() }
            '"' -> string()
            't' -> literal("true", true)
            'f' -> literal("false", false)
            'n' -> literal("null", null)
            else -> number()
        }
    }

    private fun <T> nested(read: () -> T): T {
        depth += 1
        require(depth <= MAXIMUM_DEPTH) { fault("nesting too deep") }
        val result = read()
        depth -= 1
        return result
    }

    private fun members(): Map<String, Any?> {
        at += 1
        val members = LinkedHashMap<String, Any?>()
        if (consume('}')) {
            return members
        }
        do {
            skipSpace()
            require(at < text.length && text[at] == '"') { fault("missing member name") }
            val name = string()
            require(consume(':')) { fault("missing colon") }
            members[name] = value()
        } while (consume(','))
        require(consume('}')) { fault("unterminated object") }
        return members
    }

    private fun elements(): List<Any?> {
        at += 1
        val elements = ArrayList<Any?>()
        if (consume(']')) {
            return elements
        }
        do {
            elements.add(value())
        } while (consume(','))
        require(consume(']')) { fault("unterminated array") }
        return elements
    }

    private fun string(): String {
        at += 1
        val result = StringBuilder()
        while (true) {
            require(at < text.length) { fault("unterminated string") }
            val next = text[at++]
            when (next) {
                '"' -> return result.toString()
                '\\' -> result.append(escape())
                else -> result.append(next)
            }
        }
    }

    private fun escape(): Char {
        require(at < text.length) { fault("unterminated escape") }
        return when (val next = text[at++]) {
            '"', '\\', '/' -> next
            'b' -> '\b'
            'f' -> '\u000C'
            'n' -> '\n'
            'r' -> '\r'
            't' -> '\t'
            'u' -> {
                require(at + UNICODE_DIGITS <= text.length) { fault("short unicode escape") }
                val code = text.substring(at, at + UNICODE_DIGITS).toInt(HEXADECIMAL)
                at += UNICODE_DIGITS
                code.toChar()
            }
            else -> throw IllegalArgumentException(fault("unknown escape"))
        }
    }

    private fun number(): Double {
        val start = at
        while (at < text.length && text[at] in NUMBER_CHARACTERS) {
            at += 1
        }
        return requireNotNull(text.substring(start, at).toDoubleOrNull()) { fault("invalid number") }
    }

    private fun literal(word: String, value: Boolean?): Boolean? {
        require(text.startsWith(word, at)) { fault("unknown literal") }
        at += word.length
        return value
    }

    private fun consume(expected: Char): Boolean {
        skipSpace()
        if (at < text.length && text[at] == expected) {
            at += 1
            return true
        }
        return false
    }

    private fun skipSpace() {
        while (at < text.length && text[at] in SPACE_CHARACTERS) {
            at += 1
        }
    }

    private fun fault(reason: String): String = "Invalid UI section at $at: $reason"

    internal companion object {
        private const val MAXIMUM_DEPTH = 64
        private const val UNICODE_DIGITS = 4
        private const val HEXADECIMAL = 16
        private const val NUMBER_CHARACTERS = "+-.0123456789eE"
        private const val SPACE_CHARACTERS = " \t\r\n"

        fun parse(text: String): Any? = LuxUiJson(text).document()
    }
}
