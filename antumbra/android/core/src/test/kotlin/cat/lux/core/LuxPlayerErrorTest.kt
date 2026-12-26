package cat.lux.core

import cat.lux.ErrorCode
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test
import java.io.File
import java.util.Locale

class LuxPlayerErrorTest {
    @Test
    fun theCodeIsTheMediaErrorCode() {
        LuxMediaErrorCode.entries.forEach {
            assertEquals(it, LuxPlayerError(it.value, "").code)
        }
        assertNull(LuxPlayerError(ErrorCode.CodecUnsupported.code, "").code)
    }

    @Test
    fun theMediaErrorCodesAreTheOnesCppReports() {
        val shared = File(checkNotNull(System.getProperty("lux.media.errors")))
            .readLines()
            .filter { it.isNotBlank() }
            .associate { line ->
                val (name, value) = line.split(' ')
                name to value.toInt()
            }
        assertEquals(shared, LuxMediaErrorCode.entries.associate { it.name to it.value })
        shared.forEach { (name, value) -> assertEquals(name, LuxPlayerError(value, "").code?.name) }
    }

    @Test
    fun theDetailIsTheCatalogueCodeThatStartsTheMessage() {
        ErrorCode.entries.forEach {
            assertEquals(it, LuxPlayerError(1, "LUX-%04d".format(Locale.ROOT, it.code)).detail)
            assertEquals(it, LuxPlayerError(1, "LUX-%04d: description".format(Locale.ROOT, it.code)).detail)
        }
        assertNull(LuxPlayerError(1, "").detail)
        assertNull(LuxPlayerError(1, "LUX-0000: unknown").detail)
        assertNull(LuxPlayerError(1, "failed after LUX-4001").detail)
    }
}
