import CoreGraphics

struct CaptionPlacementCase {
    let name: String
    let home: CGRect
    let safe: CGRect
    let occupied: [CGRect]
    let expected: CGPoint
}

enum CaptionPlacementCases {
    static let all: [CaptionPlacementCase] = [
        CaptionPlacementCase(
            name: "controls above leave the caption at home",
            home: CGRect(x: 40, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 0, y: 0, width: 100, height: 40),
            ],
            expected: CGPoint(x: 40, y: 40)),
        CaptionPlacementCase(
            name: "a badge moves the caption up",
            home: CGRect(x: 40, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 45, y: 45, width: 10, height: 10),
            ],
            expected: CGPoint(x: 40, y: 25)),
        CaptionPlacementCase(
            name: "a side panel moves the caption beside it",
            home: CGRect(x: 40, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 42, y: 0, width: 58, height: 100),
            ],
            expected: CGPoint(x: 22, y: 40)),
        CaptionPlacementCase(
            name: "two surfaces take the nearest clear corner",
            home: CGRect(x: 40, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 0, y: 47, width: 100, height: 53),
                CGRect(x: 48, y: 0, width: 52, height: 47),
            ],
            expected: CGPoint(x: 28, y: 27)),
        CaptionPlacementCase(
            name: "an empty rectangle occupies nothing",
            home: CGRect(x: 40, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 40, y: 40, width: 0, height: 10),
            ],
            expected: CGPoint(x: 40, y: 40)),
        CaptionPlacementCase(
            name: "controls over everything leave the caption at home",
            home: CGRect(x: 40, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 0, y: 0, width: 100, height: 100),
            ],
            expected: CGPoint(x: 40, y: 40)),
        CaptionPlacementCase(
            name: "with no free place it moves to the least covered row",
            home: CGRect(x: 40, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 0, y: 12, width: 100, height: 88),
            ],
            expected: CGPoint(x: 40, y: 0)),
        CaptionPlacementCase(
            name: "a gap shorter than the caption takes most of it",
            home: CGRect(x: 40, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 0, y: 0, width: 100, height: 60),
                CGRect(x: 0, y: 75, width: 100, height: 25),
            ],
            expected: CGPoint(x: 40, y: 55)),
        CaptionPlacementCase(
            name: "equally covered and equally close rows take the higher one",
            home: CGRect(x: 40, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 0, y: 10, width: 100, height: 80),
            ],
            expected: CGPoint(x: 40, y: 0)),
        CaptionPlacementCase(
            name: "equally covered rows take the closer one",
            home: CGRect(x: 40, y: 50, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 0, y: 10, width: 100, height: 80),
            ],
            expected: CGPoint(x: 40, y: 80)),
        CaptionPlacementCase(
            name: "controls that overlap each count",
            home: CGRect(x: 40, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 0, y: 0, width: 100, height: 100),
                CGRect(x: 0, y: 0, width: 100, height: 60),
            ],
            expected: CGPoint(x: 40, y: 60)),
        CaptionPlacementCase(
            name: "with no free place it never moves sideways",
            home: CGRect(x: 40, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 0, y: 20, width: 100, height: 80),
                CGRect(x: 0, y: 0, width: 50, height: 20),
                CGRect(x: 55, y: 0, width: 45, height: 20),
            ],
            expected: CGPoint(x: 40, y: 0)),
        CaptionPlacementCase(
            name: "an inset safe area bounds the rows",
            home: CGRect(x: 50, y: 60, width: 20, height: 20),
            safe: CGRect(x: 10, y: 20, width: 100, height: 100),
            occupied: [
                CGRect(x: 10, y: 32, width: 100, height: 88),
            ],
            expected: CGPoint(x: 50, y: 20)),
        CaptionPlacementCase(
            name: "a home outside the safe area is brought inside first",
            home: CGRect(x: 90, y: 40, width: 20, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 0, y: 12, width: 100, height: 88),
            ],
            expected: CGPoint(x: 80, y: 0)),
        CaptionPlacementCase(
            name: "a caption wider than the safe area goes to its edge",
            home: CGRect(x: 40, y: 40, width: 120, height: 20),
            safe: CGRect(x: 0, y: 0, width: 100, height: 100),
            occupied: [
                CGRect(x: 0, y: 0, width: 100, height: 100),
            ],
            expected: CGPoint(x: 0, y: 40)),
    ]
}
