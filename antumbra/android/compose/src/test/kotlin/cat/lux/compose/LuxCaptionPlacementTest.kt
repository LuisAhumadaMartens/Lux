package cat.lux.compose

import org.junit.Assert.assertEquals
import org.junit.Test

class LuxCaptionPlacementTest {
    @Test
    fun theSharedCasesPutACaptionWhereTheySay() {
        for (case in captionPlacementCases) {
            val offset = captionTarget(case.home, case.safe, case.occupied)
            assertEquals(case.name, case.expected, case.home.topLeft + offset)
        }
    }
}
