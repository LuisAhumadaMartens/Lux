package cat.lux.core

import android.os.Build
import android.system.Os
import android.system.OsConstants
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxLibraryTest {
    @Test
    fun loadsTheNativeLibraryAndReportsTheCApiVersion() {
        assertTrue(Lux.apiVersion() > 0)
    }

    @Test
    fun reportsTheSameVersionOnEveryCall() {
        assertEquals(Lux.apiVersion(), Lux.apiVersion())
    }

    @Test
    fun runsOnTheEmulatedAbiAndAtLeastTheMinimumApiLevel() {
        assertTrue(Build.SUPPORTED_ABIS.contains("x86_64"))
        assertTrue(Build.VERSION.SDK_INT >= 28)
    }

    @Test
    fun pageSizeIsAPowerOfTwoOfAtLeast4Kb() {
        val pageSize = Os.sysconf(OsConstants._SC_PAGESIZE)
        assertTrue(pageSize >= 4096)
        assertEquals(0L, pageSize and (pageSize - 1))
    }
}
