struct EventTraceStep: Sendable {
    let action: String
    let argument: Double
    let expected: [String]
}

struct EventTraceCase: Sendable {
    let name: String
    let ignored: [String]
    let steps: [EventTraceStep]
}

enum EventTraceCases {
    static let all: [EventTraceCase] = [
        EventTraceCase(
            name: "empty-src-fails",
            ignored: [],
            steps: [
                EventTraceStep(action: "set_src_empty", argument: 0, expected: ["loadstart", "error"]),
            ]),
        EventTraceCase(
            name: "load-to-canplaythrough",
            ignored: ["progress", "suspend"],
            steps: [
                EventTraceStep(action: "set_src", argument: 3000, expected: ["loadstart"]),
                EventTraceStep(action: "open", argument: 0, expected: ["durationchange", "resize", "loadedmetadata"]),
                EventTraceStep(action: "preroll", argument: 0, expected: ["loadeddata", "canplay", "canplaythrough"]),
            ]),
        EventTraceCase(
            name: "open-failure-rejects-the-pending-play",
            ignored: ["progress", "suspend"],
            steps: [
                EventTraceStep(action: "set_src", argument: 3000, expected: ["loadstart"]),
                EventTraceStep(action: "play", argument: 0, expected: ["play", "waiting"]),
                EventTraceStep(action: "fail_open", argument: 0, expected: ["error", "result:rejected"]),
            ]),
        EventTraceCase(
            name: "pause-rejects-the-pending-play",
            ignored: ["progress", "suspend"],
            steps: [
                EventTraceStep(action: "set_src", argument: 3000, expected: ["loadstart"]),
                EventTraceStep(action: "open", argument: 0, expected: ["durationchange", "resize", "loadedmetadata"]),
                EventTraceStep(action: "play", argument: 0, expected: ["play", "waiting"]),
                EventTraceStep(action: "pause", argument: 0, expected: ["timeupdate", "pause", "result:rejected"]),
            ]),
        EventTraceCase(
            name: "play-before-data",
            ignored: ["progress", "suspend"],
            steps: [
                EventTraceStep(action: "set_src", argument: 3000, expected: ["loadstart"]),
                EventTraceStep(action: "open", argument: 0, expected: ["durationchange", "resize", "loadedmetadata"]),
                EventTraceStep(action: "play", argument: 0, expected: ["play", "waiting"]),
                EventTraceStep(action: "preroll", argument: 0, expected: ["loadeddata", "canplay", "playing", "result:ok", "canplaythrough"]),
            ]),
        EventTraceCase(
            name: "play-then-pause",
            ignored: ["progress", "suspend"],
            steps: [
                EventTraceStep(action: "set_src", argument: 3000, expected: ["loadstart"]),
                EventTraceStep(action: "open", argument: 0, expected: ["durationchange", "resize", "loadedmetadata"]),
                EventTraceStep(action: "preroll", argument: 0, expected: ["loadeddata", "canplay", "canplaythrough"]),
                EventTraceStep(action: "play", argument: 0, expected: ["play", "playing", "result:ok"]),
                EventTraceStep(action: "presenting", argument: 0, expected: []),
                EventTraceStep(action: "pause", argument: 0, expected: ["timeupdate", "pause"]),
            ]),
        EventTraceCase(
            name: "playback-to-the-end",
            ignored: ["progress", "suspend"],
            steps: [
                EventTraceStep(action: "set_src", argument: 600, expected: ["loadstart"]),
                EventTraceStep(action: "open", argument: 0, expected: ["durationchange", "resize", "loadedmetadata"]),
                EventTraceStep(action: "preroll", argument: 0, expected: ["loadeddata", "canplay", "canplaythrough"]),
                EventTraceStep(action: "play", argument: 0, expected: ["play", "playing", "result:ok"]),
                EventTraceStep(action: "presenting", argument: 0, expected: []),
                EventTraceStep(action: "finish_playback", argument: 0, expected: ["timeupdate", "pause", "ended"]),
            ]),
        EventTraceCase(
            name: "rate-and-volume-changes",
            ignored: [],
            steps: [
                EventTraceStep(action: "set_rate", argument: 2, expected: ["ratechange"]),
                EventTraceStep(action: "set_volume", argument: 0.5, expected: ["volumechange"]),
                EventTraceStep(action: "set_muted", argument: 1, expected: ["volumechange"]),
            ]),
        EventTraceCase(
            name: "reload",
            ignored: ["progress", "suspend"],
            steps: [
                EventTraceStep(action: "set_src", argument: 3000, expected: ["loadstart"]),
                EventTraceStep(action: "open", argument: 0, expected: ["durationchange", "resize", "loadedmetadata"]),
                EventTraceStep(action: "load", argument: 0, expected: ["abort", "emptied", "loadstart"]),
            ]),
        EventTraceCase(
            name: "seek-while-playing",
            ignored: ["progress", "suspend"],
            steps: [
                EventTraceStep(action: "set_src", argument: 3000, expected: ["loadstart"]),
                EventTraceStep(action: "open", argument: 0, expected: ["durationchange", "resize", "loadedmetadata"]),
                EventTraceStep(action: "preroll", argument: 0, expected: ["loadeddata", "canplay", "canplaythrough"]),
                EventTraceStep(action: "play", argument: 0, expected: ["play", "playing", "result:ok"]),
                EventTraceStep(action: "presenting", argument: 0, expected: []),
                EventTraceStep(action: "seek", argument: 1, expected: ["seeking", "timeupdate", "waiting"]),
                EventTraceStep(action: "complete_seek", argument: 0, expected: ["timeupdate", "seeked", "canplay", "playing"]),
            ]),
        EventTraceCase(
            name: "stalled-source",
            ignored: ["progress"],
            steps: [
                EventTraceStep(action: "set_src", argument: 3000, expected: ["loadstart"]),
                EventTraceStep(action: "advance", argument: 2999, expected: []),
                EventTraceStep(action: "advance", argument: 1, expected: ["stalled"]),
                EventTraceStep(action: "advance", argument: 9000, expected: []),
            ]),
    ]
}
