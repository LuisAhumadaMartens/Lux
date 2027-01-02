import Foundation
import Network

final class LoopbackServer: Sendable {
    private let listener: NWListener
    private let root: URL
    private let queue = DispatchQueue(label: "cat.lux.sample.loopback")

    init(root: URL) throws {
        let parameters = NWParameters.tcp
        parameters.requiredLocalEndpoint = .hostPort(host: "127.0.0.1", port: .any)
        listener = try NWListener(using: parameters)
        self.root = root
    }

    func start() async throws -> String {
        let root = root
        let queue = queue
        listener.newConnectionHandler = { connection in
            connection.start(queue: queue)
            Self.receive(on: connection, buffered: Data(), root: root)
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
        guard let port = listener.port else { throw URLError(.cannotConnectToHost) }
        return "http://127.0.0.1:\(port.rawValue)"
    }

    func stop() {
        listener.cancel()
    }

    private static func receive(on connection: NWConnection, buffered: Data, root: URL) {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 65536) { data, _, complete, error in
            var request = buffered
            request.append(data ?? Data())
            if request.range(of: Data("\r\n\r\n".utf8)) != nil {
                respond(on: connection, to: String(decoding: request, as: UTF8.self), root: root)
            } else if complete || error != nil {
                connection.cancel()
            } else {
                receive(on: connection, buffered: request, root: root)
            }
        }
    }

    private static func respond(on connection: NWConnection, to request: String, root: URL) {
        let lines = request.components(separatedBy: "\r\n")
        let parts = lines.first?.split(separator: " ") ?? []
        let name = parts.count > 1 ? URL(fileURLWithPath: String(parts[1])).lastPathComponent : ""
        var body = Data()
        var head = "HTTP/1.1 404 Not Found\r\n"
        if let file = try? Data(contentsOf: root.appendingPathComponent(name)) {
            body = file
            head = "HTTP/1.1 200 OK\r\n"
            if let range = lines.map({ $0.lowercased() }).first(where: { $0.hasPrefix("range: bytes=") }) {
                let bounds = range.dropFirst("range: bytes=".count).split(separator: "-", omittingEmptySubsequences: false)
                let first = bounds.first.flatMap { Int($0) } ?? 0
                let last = min(bounds.dropFirst().first.flatMap { Int($0) } ?? file.count - 1, file.count - 1)
                if first <= last {
                    body = file.subdata(in: first..<(last + 1))
                    head = "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes \(first)-\(last)/\(file.count)\r\n"
                } else {
                    body = Data()
                    head = "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */\(file.count)\r\n"
                }
            }
        }
        head += "Content-Type: \(contentType(name))\r\nAccept-Ranges: bytes\r\n"
        head += "Content-Length: \(body.count)\r\nConnection: close\r\n\r\n"
        var response = Data(head.utf8)
        if parts.first != "HEAD" {
            response.append(body)
        }
        connection.send(content: response, completion: .contentProcessed { _ in connection.cancel() })
    }

    private static func contentType(_ name: String) -> String {
        switch (name as NSString).pathExtension {
        case "m3u8": "application/vnd.apple.mpegurl"
        case "vtt": "text/vtt"
        case "mov": "video/quicktime"
        default: "video/mp4"
        }
    }
}
