package cat.lux.session

import android.content.Context
import android.content.Intent
import android.os.Build
import android.os.Looper
import android.util.Rational
import androidx.test.core.app.ActivityScenario
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.settings.LuxSettings
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxPictureInPictureTest {
    private val context = ApplicationProvider.getApplicationContext<Context>()
    private val target = RecordingTarget()

    @Before
    fun clear() {
        TestActivity.modes.clear()
    }

    private fun withController(block: (TestActivity, LuxPictureInPicture) -> Unit) {
        ActivityScenario.launch(TestActivity::class.java).use { scenario ->
            lateinit var activity: TestActivity
            lateinit var pictureInPicture: LuxPictureInPicture
            scenario.onActivity {
                activity = it
                pictureInPicture = LuxPictureInPicture(it, target, Looper.getMainLooper())
                it.controller = pictureInPicture
            }
            assumeTrue(pictureInPicture.isSupported)
            try {
                block(activity, pictureInPicture)
            } finally {
                onMain {
                    pictureInPicture.close()
                    activity.finish()
                }
            }
        }
    }

    @Test
    fun itEntersWithTheAspectRatioAndExits() {
        withController { _, pictureInPicture ->
            onMain {
                pictureInPicture.aspectRatio = Rational(4, 3)
                assertTrue(pictureInPicture.enter())
            }
            val entered = TestActivity.modes.next()
            assertTrue(entered.first)
            assertEquals(4.0 / 3.0, entered.second, 0.2)
            assertTrue(pictureInPicture.isActive.value)

            context.startActivity(
                Intent(context, TestActivity::class.java)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_REORDER_TO_FRONT),
            )

            assertFalse(TestActivity.modes.next().first)
            assertFalse(pictureInPicture.isActive.value)
        }
    }

    @Test
    fun aRequestDuringAnAdBreakWaitsForItsEnd() {
        withController { activity, pictureInPicture ->
            onMain {
                pictureInPicture.adBreakActive = true
                assertTrue(pictureInPicture.enter())
                assertFalse(activity.isInPictureInPictureMode)
                pictureInPicture.adBreakActive = false
            }

            assertTrue(TestActivity.modes.next().first)
        }
    }

    @Test
    fun theSettingTurnsItOff() {
        target.settings[LuxSettings.UI_PIP_ENABLED.name] = false
        withController { activity, pictureInPicture ->
            onMain {
                assertFalse(pictureInPicture.enter())
                assertFalse(activity.isInPictureInPictureMode)
            }
        }
    }

    @Test
    fun leavingTheApplicationEntersAutomaticallyBeforeAndroid12() {
        assumeTrue(Build.VERSION.SDK_INT < Build.VERSION_CODES.S)
        withController { _, pictureInPicture ->
            onMain {
                target.play()
                pictureInPicture.onUserLeaveHint()
            }

            assertTrue(TestActivity.modes.next().first)
        }
    }
}
