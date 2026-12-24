import AVFoundation
import Foundation
import LuxConsumer
import LuxPlayerUI
import Network
import UIKit
import XCTest

final class ClipServer: Sendable {
    private let listener: NWListener
    private let clip: Data
    private let captions: Data
    private let queue = DispatchQueue(label: "cat.lux.tests.clip-server")

    init(clip: Data, captions: Data = Data()) throws {
        let parameters = NWParameters.tcp
        parameters.requiredLocalEndpoint = .hostPort(host: "127.0.0.1", port: .any)
        listener = try NWListener(using: parameters)
        self.clip = clip
        self.captions = captions
    }

    func start() async throws -> String {
        let clip = clip
        let captions = captions
        let queue = queue
        listener.newConnectionHandler = { connection in
            connection.start(queue: queue)
            Self.receive(on: connection, buffered: Data(), clip: clip, captions: captions)
        }
        let listener = listener
        try await withCheckedThrowingContinuation { (continuation: CheckedContinuation<Void, any Error>) in
            listener.stateUpdateHandler = { state in
                switch state {
                case .ready:
                    listener.stateUpdateHandler = nil
                    continuation.resume()
                case .failed(let error):
                    listener.stateUpdateHandler = nil
                    continuation.resume(throwing: error)
                default:
                    break
                }
            }
            listener.start(queue: queue)
        }
        let port = try XCTUnwrap(listener.port)
        return "http://127.0.0.1:\(port.rawValue)/clip.mp4"
    }

    func stop() {
        listener.cancel()
    }

    private static func receive(on connection: NWConnection, buffered: Data, clip: Data, captions: Data) {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 65536) { data, _, complete, error in
            var request = buffered
            request.append(data ?? Data())
            if request.range(of: Data("\r\n\r\n".utf8)) != nil {
                let text = String(decoding: request, as: UTF8.self)
                respond(on: connection, to: text, clip: text.hasPrefix("GET /captions.vtt ") ? captions : clip)
            } else if complete || error != nil {
                connection.cancel()
            } else {
                receive(on: connection, buffered: request, clip: clip, captions: captions)
            }
        }
    }

    private static func respond(on connection: NWConnection, to request: String, clip: Data) {
        let lines = request.lowercased().components(separatedBy: "\r\n")
        var body = clip
        var head = "HTTP/1.1 200 OK\r\n"
        if let range = lines.first(where: { $0.hasPrefix("range: bytes=") }) {
            let bounds = range.dropFirst("range: bytes=".count).split(separator: "-", omittingEmptySubsequences: false)
            let first = bounds.first.flatMap { Int($0) } ?? 0
            let last = min(bounds.dropFirst().first.flatMap { Int($0) } ?? clip.count - 1, clip.count - 1)
            if first <= last {
                body = clip.subdata(in: first..<(last + 1))
                head = "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes \(first)-\(last)/\(clip.count)\r\n"
            } else {
                body = Data()
                head = "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */\(clip.count)\r\n"
            }
        }
        head += "Content-Type: video/mp4\r\nAccept-Ranges: bytes\r\n"
        head += "Content-Length: \(body.count)\r\nConnection: close\r\n\r\n"
        var response = Data(head.utf8)
        if !request.hasPrefix("HEAD ") {
            response.append(body)
        }
        connection.send(content: response, completion: .contentProcessed { _ in connection.cancel() })
    }
}

@MainActor
final class LuxPlaybackTests: XCTestCase {
    private func startServer() async throws -> (ClipServer, String) {
        let fixture = try XCTUnwrap(Bundle.module.url(forResource: "h264_high_bframes", withExtension: "mp4"))
        let server = try ClipServer(clip: Data(contentsOf: fixture))
        return (server, try await server.start())
    }

    private func wait(for condition: () throws -> Bool) async throws {
        let deadline = ContinuousClock.now + .seconds(30)
        while try !condition() {
            if ContinuousClock.now > deadline {
                XCTFail("The player did not reach the expected state")
                return
            }
            try await Task.sleep(for: .milliseconds(20))
        }
    }

    func testAClipPlaysToTheEndIntoTheHostLayer() async throws {
        let (server, address) = try await startServer()
        defer { server.stop() }
        let player = try LuxPlayer()
        defer { try? player.close() }
        let host = CALayer()
        host.bounds = CGRect(x: 0, y: 0, width: 320, height: 180)
        try player.setVideoOutput(host)
        let events = player.events
        let ended = Task {
            for await event in events {
                if case .ended = event {
                    return true
                }
            }
            return false
        }
        defer { ended.cancel() }

        try await player.load(address)

        XCTAssertGreaterThan(try player.duration, 0)
        let picture = try XCTUnwrap(host.sublayers?.first as? AVSampleBufferDisplayLayer)
        XCTAssertEqual(host.sublayers?.count, 1)
        XCTAssertEqual(picture.frame, host.bounds)

        try await player.play()
        try await wait { try player.currentTime >= player.duration - 0.05 }
        let reachedEnd = await ended.value
        XCTAssertTrue(reachedEnd)

        try player.setVideoOutput(nil)
        XCTAssertNil(picture.superlayer)
    }

    func testSystemIntegrationFollowsARealPlayer() async throws {
        let (server, address) = try await startServer()
        defer { server.stop() }
        let player = try LuxPlayer()
        defer { try? player.close() }
        let host = CALayer()
        host.bounds = CGRect(x: 0, y: 0, width: 320, height: 180)
        try player.setVideoOutput(host)
        let transport = LuxPlayerTransport(player: player)
        XCTAssertNil(transport.snapshot())

        try await player.load(address)

        let loaded = try XCTUnwrap(transport.snapshot())
        XCTAssertEqual(loaded.duration, try player.duration)
        XCTAssertFalse(loaded.playing)
        XCTAssertFalse(loaded.inAdBreak)
        XCTAssertEqual(loaded.seekable?.upperBound, try player.duration)

        transport.play()
        try await wait { try player.currentTime > 0 }
        XCTAssertEqual(transport.snapshot()?.playing, true)
        transport.pause()
        XCTAssertEqual(transport.snapshot()?.playing, false)
        transport.seek(to: 0)
        try await wait { try !player.isSeeking && player.currentTime == 0 }
    }

    func testTheVideoViewShowsThePictureAndFollowsItsSize() async throws {
        let (server, address) = try await startServer()
        defer { server.stop() }
        let player = try LuxPlayer()
        defer { try? player.close() }
        let view = LuxVideoUIView(player: player)
        view.frame = CGRect(x: 0, y: 0, width: 320, height: 180)
        XCTAssertNil(view.failure)

        try await player.load(address)

        let picture = try XCTUnwrap(view.layer.sublayers?.first as? AVSampleBufferDisplayLayer)
        XCTAssertEqual(picture.frame, view.bounds)
        view.frame = CGRect(x: 0, y: 0, width: 640, height: 360)
        XCTAssertEqual(picture.frame, view.bounds)

        view.player = nil
        XCTAssertNil(picture.superlayer)
    }

    func testAViewThatLetsGoKeepsAnotherViewsPicture() async throws {
        let (server, address) = try await startServer()
        defer { server.stop() }
        let player = try LuxPlayer()
        defer { try? player.close() }
        let first = LuxVideoUIView(player: player)
        first.frame = CGRect(x: 0, y: 0, width: 320, height: 180)
        let second = LuxVideoUIView(player: player)
        second.frame = CGRect(x: 0, y: 0, width: 160, height: 90)
        try await player.load(address)

        first.player = nil

        XCTAssertEqual(second.layer.sublayers?.count, 1)
        XCTAssertEqual(first.layer.sublayers?.count ?? 0, 0)
    }
}
