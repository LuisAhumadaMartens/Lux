import LuxConsumer

@MainActor
func startPlayback(_ player: LuxPlayer, source: String) async throws -> Task<Void, Never> {
    try player.setSetting(true, for: LuxSettings.textEnabled)
    try player.setSource(source)
    let events = player.events
    let observer = Task { @MainActor in
        for await event in events {
            if case let .timeUpdate(_, currentTime, duration) = event {
                print(currentTime, duration)
            }
        }
    }

    do {
        try player.load()
        try await player.play()
        return observer
    } catch {
        observer.cancel()
        throw error
    }
}
