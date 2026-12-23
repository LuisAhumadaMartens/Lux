import Foundation
import LuxConsumer
import XCTest

private final class MemoryTask: LuxHTTPTask {
    func cancel() {}
    func pause() {}
    func resume() {}
}

private final class MemoryTransport: LuxHTTPTransport, @unchecked Sendable {
    private let file: Data?
    private let lock = NSLock()
    private var received: [LuxHTTPRequest] = []

    init(file: Data?) {
        self.file = file
    }

    var requests: [LuxHTTPRequest] {
        lock.withLock { received }
    }

    func start(_ request: LuxHTTPRequest, exchange: LuxHTTPExchange) -> any LuxHTTPTask {
        lock.withLock { received.append(request) }
        do {
            guard let file else {
                try exchange.fail(.invalidRequest)
                return MemoryTask()
            }
            let offset = Int(request.range?.offset ?? 0)
            let length = min(request.range?.length.map(Int.init) ?? file.count, file.count - offset)
            var headers = [
                LuxHTTPHeader(name: "Content-Type", value: "video/mp4"),
                LuxHTTPHeader(name: "Content-Length", value: "\(length)"),
                LuxHTTPHeader(name: "Accept-Ranges", value: "bytes"),
            ]
            if request.range != nil {
                headers.append(LuxHTTPHeader(
                    name: "Content-Range",
                    value: "bytes \(offset)-\(offset + length - 1)/\(file.count)"
                ))
            }
            try exchange.respond(LuxHTTPResponse(
                status: request.range == nil ? 200 : 206,
                headers: headers,
                isBuffered: true
            ))
            try exchange.receive(file.subdata(in: offset..<offset + length))
            try exchange.finish()
        } catch {
            XCTAssertEqual(error as? LuxError, .invalidHandle)
        }
        return MemoryTask()
    }
}

final class LuxHTTPTransportTests: XCTestCase {
    private static let source = "https://media.example.test/clip.mp4"

    @MainActor
    private func makePlayer(_ transport: any LuxHTTPTransport) throws -> LuxPlayer {
        do {
            return try LuxPlayer(httpTransport: transport)
        } catch LuxError.unsupported {
            throw XCTSkip("This build links no platform port")
        }
    }

    @MainActor
    func testThePlayerReleasesTheTransport() throws {
        weak var released: MemoryTransport?
        do {
            let transport = MemoryTransport(file: nil)
            released = transport
            do {
                let player = try LuxPlayer(httpTransport: transport)
                try player.close()
            } catch LuxError.unsupported {}
        }
        XCTAssertNil(released)
    }

    @MainActor
    func testAPlayerLoadsThroughTheApplicationTransport() async throws {
        let fixture = Bundle.module.url(forResource: "h264_high_bframes", withExtension: "mp4")
        let transport = MemoryTransport(file: try fixture.map { try Data(contentsOf: $0) })
        let player = try makePlayer(transport)
        guard fixture != nil else {
            throw XCTSkip("The test bundle carries no media fixture")
        }

        try await player.load(Self.source)

        XCTAssertGreaterThan(try player.duration, 0)
        XCTAssertEqual(transport.requests.first?.url, Self.source)
        XCTAssertEqual(transport.requests.first?.method, .get)
        try player.close()
    }

    @MainActor
    func testARefusedRequestFailsTheLoad() async throws {
        let transport = MemoryTransport(file: nil)
        let player = try makePlayer(transport)

        do {
            try await player.load(Self.source)
            XCTFail("The load succeeded without a response")
        } catch is LuxMediaError {}

        XCTAssertFalse(transport.requests.isEmpty)
        try player.close()
    }

    @MainActor
    func testTheExampleTransportIsAcceptedByThePlayer() throws {
        let player = try makePlayer(SessionTransport())
        try player.close()
    }
}
