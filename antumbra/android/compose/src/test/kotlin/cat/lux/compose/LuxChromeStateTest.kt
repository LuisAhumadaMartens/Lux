package cat.lux.compose

import androidx.compose.runtime.State
import org.junit.Assert.assertEquals
import org.junit.Test

class LuxChromeStateTest {
    @Test
    fun theLegacyJvmConstructorRemainsPublic() {
        val constructor =
            LuxChromeState::class.java.getConstructor(
                State::class.java,
                State::class.java,
                State::class.java,
                State::class.java,
                State::class.java,
                State::class.java,
                Function0::class.java,
                Function3::class.java,
                Function1::class.java,
            )

        assertEquals(LuxChromeState::class.java, constructor.declaringClass)
    }
}
