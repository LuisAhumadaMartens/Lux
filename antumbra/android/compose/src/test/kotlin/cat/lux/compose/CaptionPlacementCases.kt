package cat.lux.compose

import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect

internal class CaptionPlacementCase(
    val name: String,
    val home: Rect,
    val safe: Rect,
    val occupied: List<Rect>,
    val expected: Offset,
)

internal val captionPlacementCases: List<CaptionPlacementCase> = listOf(
    CaptionPlacementCase(
        name = "controls above leave the caption at home",
        home = Rect(40f, 40f, 60f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(0f, 0f, 100f, 40f),
        ),
        expected = Offset(40f, 40f),
    ),
    CaptionPlacementCase(
        name = "a badge moves the caption up",
        home = Rect(40f, 40f, 60f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(45f, 45f, 55f, 55f),
        ),
        expected = Offset(40f, 25f),
    ),
    CaptionPlacementCase(
        name = "a side panel moves the caption beside it",
        home = Rect(40f, 40f, 60f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(42f, 0f, 100f, 100f),
        ),
        expected = Offset(22f, 40f),
    ),
    CaptionPlacementCase(
        name = "two surfaces take the nearest clear corner",
        home = Rect(40f, 40f, 60f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(0f, 47f, 100f, 100f),
            Rect(48f, 0f, 100f, 47f),
        ),
        expected = Offset(28f, 27f),
    ),
    CaptionPlacementCase(
        name = "an empty rectangle occupies nothing",
        home = Rect(40f, 40f, 60f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(40f, 40f, 40f, 50f),
        ),
        expected = Offset(40f, 40f),
    ),
    CaptionPlacementCase(
        name = "controls over everything leave the caption at home",
        home = Rect(40f, 40f, 60f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(0f, 0f, 100f, 100f),
        ),
        expected = Offset(40f, 40f),
    ),
    CaptionPlacementCase(
        name = "with no free place it moves to the least covered row",
        home = Rect(40f, 40f, 60f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(0f, 12f, 100f, 100f),
        ),
        expected = Offset(40f, 0f),
    ),
    CaptionPlacementCase(
        name = "a gap shorter than the caption takes most of it",
        home = Rect(40f, 40f, 60f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(0f, 0f, 100f, 60f),
            Rect(0f, 75f, 100f, 100f),
        ),
        expected = Offset(40f, 55f),
    ),
    CaptionPlacementCase(
        name = "equally covered and equally close rows take the higher one",
        home = Rect(40f, 40f, 60f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(0f, 10f, 100f, 90f),
        ),
        expected = Offset(40f, 0f),
    ),
    CaptionPlacementCase(
        name = "equally covered rows take the closer one",
        home = Rect(40f, 50f, 60f, 70f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(0f, 10f, 100f, 90f),
        ),
        expected = Offset(40f, 80f),
    ),
    CaptionPlacementCase(
        name = "controls that overlap each count",
        home = Rect(40f, 40f, 60f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(0f, 0f, 100f, 100f),
            Rect(0f, 0f, 100f, 60f),
        ),
        expected = Offset(40f, 60f),
    ),
    CaptionPlacementCase(
        name = "with no free place it never moves sideways",
        home = Rect(40f, 40f, 60f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(0f, 20f, 100f, 100f),
            Rect(0f, 0f, 50f, 20f),
            Rect(55f, 0f, 100f, 20f),
        ),
        expected = Offset(40f, 0f),
    ),
    CaptionPlacementCase(
        name = "an inset safe area bounds the rows",
        home = Rect(50f, 60f, 70f, 80f),
        safe = Rect(10f, 20f, 110f, 120f),
        occupied = listOf(
            Rect(10f, 32f, 110f, 120f),
        ),
        expected = Offset(50f, 20f),
    ),
    CaptionPlacementCase(
        name = "a home outside the safe area is brought inside first",
        home = Rect(90f, 40f, 110f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(0f, 12f, 100f, 100f),
        ),
        expected = Offset(80f, 0f),
    ),
    CaptionPlacementCase(
        name = "a caption wider than the safe area goes to its edge",
        home = Rect(40f, 40f, 160f, 60f),
        safe = Rect(0f, 0f, 100f, 100f),
        occupied = listOf(
            Rect(0f, 0f, 100f, 100f),
        ),
        expected = Offset(0f, 40f),
    ),
)
