package cat.lux.compose

import android.content.res.Configuration
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.junit4.accessibility.enableAccessibilityChecks
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.tryPerformAccessibilityChecks
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.filters.SdkSuppress
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxUiLayout
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@OptIn(ExperimentalTestApi::class)
@RunWith(AndroidJUnit4::class)
class LuxPlayerAccessibilityTest {
    @get:Rule
    val compose = createComposeRule()

    @Test
    @SdkSuppress(minSdkVersion = 34)
    fun theAccessibilityScanFindsNothingInAnySharedVector() {
        val layout = deviceLayout()
        val vectors = LuxUiVectors.load().map { it.inLayout(layout) }
        var shown by mutableStateOf(vectors.first())
        compose.enableAccessibilityChecks()
        compose.setContent {
            key(shown) {
                val state = remember { shown.state() }
                Box(modifier = Modifier.fillMaxSize().background(Color.Black)) {
                    LuxPlayerChrome(state)
                }
            }
        }
        for (vector in vectors) {
            shown = vector
            compose.waitForIdle()
            try {
                compose.onRoot().tryPerformAccessibilityChecks()
            } catch (failure: Throwable) {
                throw AssertionError("${vector.name} ($layout): ${failure.message}", failure)
            }
        }
    }

    private fun deviceLayout(): LuxUiLayout {
        val configuration = InstrumentationRegistry.getInstrumentation().targetContext.resources.configuration
        val type = configuration.uiMode and Configuration.UI_MODE_TYPE_MASK
        return if (type == Configuration.UI_MODE_TYPE_TELEVISION) LuxUiLayout.Tv else LuxUiLayout.Mobile
    }
}
