import LuxConsumer

struct AdTimelineCase: Sendable {
    enum Breaks: Sendable {
        case stitched([LuxStitchedAdBreak])
        case serverGuided([LuxServerGuidedAdBreak])
        case clientSide([LuxClientSideAdBreak])
    }

    let name: String
    let breaks: Breaks
    let expected: [LuxAdBreak]
}

enum AdTimelineCases {
    static let all: [AdTimelineCase] = [
        AdTimelineCase(
            name: "client-side",
            breaks: .clientSide([
                LuxClientSideAdBreak(id: "pre", contentStart: 0),
                LuxClientSideAdBreak(id: "mid", contentStart: 20),
            ]),
            expected: [
                LuxAdBreak(id: "pre", start: 0, end: 0, contentStart: 0, contentResume: 0),
                LuxAdBreak(id: "mid", start: 20, end: 20, contentStart: 20, contentResume: 20),
            ]),
        AdTimelineCase(
            name: "server-guided-insert",
            breaks: .serverGuided([
                LuxServerGuidedAdBreak(id: "pre", contentStart: 0, duration: 10, resumeOffset: 0),
                LuxServerGuidedAdBreak(id: "mid", contentStart: 20, duration: 15, resumeOffset: 0),
            ]),
            expected: [
                LuxAdBreak(id: "pre", start: 0, end: 10, contentStart: 0, contentResume: 0),
                LuxAdBreak(id: "mid", start: 30, end: 45, contentStart: 20, contentResume: 20),
            ]),
        AdTimelineCase(
            name: "server-guided-replace",
            breaks: .serverGuided([
                LuxServerGuidedAdBreak(id: "mid", contentStart: 20, duration: 15),
            ]),
            expected: [
                LuxAdBreak(id: "mid", start: 20, end: 35, contentStart: 20, contentResume: 35),
            ]),
        AdTimelineCase(
            name: "stitched-mid-rolls",
            breaks: .stitched([
                LuxStitchedAdBreak(id: "first", start: 20, duration: 10),
                LuxStitchedAdBreak(id: "second", start: 60, duration: 30),
            ]),
            expected: [
                LuxAdBreak(id: "first", start: 20, end: 30, contentStart: 20, contentResume: 20),
                LuxAdBreak(id: "second", start: 60, end: 90, contentStart: 50, contentResume: 50),
            ]),
        AdTimelineCase(
            name: "stitched-pre-mid-and-post",
            breaks: .stitched([
                LuxStitchedAdBreak(id: "pre", start: 0, duration: 10),
                LuxStitchedAdBreak(id: "mid", start: 30, duration: 15),
                LuxStitchedAdBreak(id: "post", start: 110, duration: 10),
            ]),
            expected: [
                LuxAdBreak(id: "pre", start: 0, end: 10, contentStart: 0, contentResume: 0),
                LuxAdBreak(id: "mid", start: 30, end: 45, contentStart: 20, contentResume: 20),
                LuxAdBreak(id: "post", start: 110, end: 120, contentStart: 85, contentResume: 85),
            ]),
    ]
}
