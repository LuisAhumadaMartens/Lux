import Lux
import Foundation

public enum LuxHTTPMethod: Sendable, Equatable {
    case get
    case head
    case post
}

public enum LuxHTTPRequestClass: Sendable, Equatable {
    case manifest
    case licence
    case initialization
    case media
    case prefetch
}

public enum LuxHTTPPriority: Sendable, Equatable {
    case low
    case normal
    case high
}

public enum LuxHTTPProtocol: Sendable, Equatable {
    case unknown
    case http1_0
    case http1_1
    case http2
    case http3
}

public enum LuxHTTPFailure: Sendable, Equatable {
    case connection
    case timeout
    case tls
    case redirect
    case invalidRequest
}

public struct LuxHTTPHeader: Sendable, Equatable {
    public let name: String
    public let value: String

    public init(name: String, value: String) {
        self.name = name
        self.value = value
    }
}

public struct LuxHTTPByteRange: Sendable, Equatable {
    public let offset: UInt64
    public let length: UInt64?

    public init(offset: UInt64, length: UInt64? = nil) {
        self.offset = offset
        self.length = length
    }
}

public struct LuxHTTPRequest: Sendable, Equatable {
    public let method: LuxHTTPMethod
    public let requestClass: LuxHTTPRequestClass
    public let priority: LuxHTTPPriority
    public let url: String
    public let headers: [LuxHTTPHeader]
    public let body: Data
    public let range: LuxHTTPByteRange?
    public let includesCredentials: Bool
    public let allowsHTTPSDowngrade: Bool
    public let maximumRedirects: Int
    public let connectTimeout: Duration

    public init(
        method: LuxHTTPMethod = .get,
        requestClass: LuxHTTPRequestClass = .media,
        priority: LuxHTTPPriority = .normal,
        url: String,
        headers: [LuxHTTPHeader] = [],
        body: Data = Data(),
        range: LuxHTTPByteRange? = nil,
        includesCredentials: Bool = false,
        allowsHTTPSDowngrade: Bool = false,
        maximumRedirects: Int = 20,
        connectTimeout: Duration = .seconds(10)
    ) {
        self.method = method
        self.requestClass = requestClass
        self.priority = priority
        self.url = url
        self.headers = headers
        self.body = body
        self.range = range
        self.includesCredentials = includesCredentials
        self.allowsHTTPSDowngrade = allowsHTTPSDowngrade
        self.maximumRedirects = maximumRedirects
        self.connectTimeout = connectTimeout
    }
}

public struct LuxHTTPResponse: Sendable, Equatable {
    public let status: Int
    public let headers: [LuxHTTPHeader]
    public let finalURL: String?
    public let networkProtocol: LuxHTTPProtocol
    public let isBuffered: Bool

    public init(
        status: Int,
        headers: [LuxHTTPHeader] = [],
        finalURL: String? = nil,
        networkProtocol: LuxHTTPProtocol = .unknown,
        isBuffered: Bool = false
    ) {
        self.status = status
        self.headers = headers
        self.finalURL = finalURL
        self.networkProtocol = networkProtocol
        self.isBuffered = isBuffered
    }
}

public protocol LuxHTTPTask: AnyObject, Sendable {
    func cancel()
    func pause()
    func resume()
}

public protocol LuxHTTPTransport: AnyObject, Sendable {
    func start(_ request: LuxHTTPRequest, exchange: LuxHTTPExchange) -> any LuxHTTPTask
}

public struct LuxHTTPExchange: Sendable {
    private let handle: lux_http_handle
    private let bridge: HTTPTransportBridge

    fileprivate init(handle: lux_http_handle, bridge: HTTPTransportBridge) {
        self.handle = handle
        self.bridge = bridge
    }

    public func respond(_ response: LuxHTTPResponse) throws {
        guard let status = UInt32(exactly: response.status) else {
            throw LuxError.invalidArgument
        }
        let strings = response.headers.flatMap { [$0.name, $0.value] }
        let result = withUTF8Buffers(strings + [response.finalURL ?? ""]) { buffers in
            var headers: [lux_http_header] = []
            for index in response.headers.indices {
                headers.append(lux_http_header(
                    name: buffers[2 * index].baseAddress,
                    name_size: buffers[2 * index].count,
                    value: buffers[2 * index + 1].baseAddress,
                    value_size: buffers[2 * index + 1].count
                ))
            }
            return headers.withUnsafeBufferPointer { headers in
                var native = lux_http_response()
                native.struct_size = UInt32(MemoryLayout<lux_http_response>.size)
                native.status = status
                native.`protocol` = response.networkProtocol.native
                native.buffered = response.isBuffered ? 1 : 0
                native.final_url = buffers[strings.count].baseAddress
                native.final_url_size = buffers[strings.count].count
                native.headers = headers.baseAddress
                native.header_count = headers.count
                return lux_http_request_respond(handle, &native)
            }
        }
        try check(result)
    }

    public func receive(_ data: Data) throws {
        let result = data.withUnsafeBytes { bytes in
            lux_http_request_receive(handle, bytes.bindMemory(to: UInt8.self).baseAddress, bytes.count)
        }
        try check(result)
    }

    public func finish() throws {
        try check(lux_http_request_finish(handle))
        bridge.ended(handle)
    }

    public func fail(_ failure: LuxHTTPFailure) throws {
        try check(lux_http_request_fail(handle, failure.native))
        bridge.ended(handle)
    }

    private func check(_ status: lux_status) throws {
        switch status {
        case LUX_STATUS_OK:
            return
        case LUX_STATUS_INVALID_HANDLE:
            bridge.ended(handle)
            throw LuxError.invalidHandle
        case LUX_STATUS_INVALID_ARGUMENT:
            throw LuxError.invalidArgument
        default:
            throw LuxError.unknown(status)
        }
    }
}

private extension LuxHTTPProtocol {
    var native: UInt32 {
        switch self {
        case .unknown: UInt32(LUX_HTTP_PROTOCOL_UNKNOWN)
        case .http1_0: UInt32(LUX_HTTP_PROTOCOL_1_0)
        case .http1_1: UInt32(LUX_HTTP_PROTOCOL_1_1)
        case .http2: UInt32(LUX_HTTP_PROTOCOL_2)
        case .http3: UInt32(LUX_HTTP_PROTOCOL_3)
        }
    }
}

private extension LuxHTTPFailure {
    var native: UInt32 {
        switch self {
        case .connection: UInt32(LUX_HTTP_FAILURE_CONNECTION)
        case .timeout: UInt32(LUX_HTTP_FAILURE_TIMEOUT)
        case .tls: UInt32(LUX_HTTP_FAILURE_TLS)
        case .redirect: UInt32(LUX_HTTP_FAILURE_REDIRECT)
        case .invalidRequest: UInt32(LUX_HTTP_FAILURE_INVALID_REQUEST)
        }
    }
}

private func withUTF8Buffers<Result>(
    _ strings: [String],
    _ body: ([UnsafeBufferPointer<CChar>]) -> Result
) -> Result {
    let storage = strings.map { string in
        let buffer = UnsafeMutableBufferPointer<CChar>.allocate(capacity: string.utf8.count)
        _ = buffer.initialize(from: string.utf8.lazy.map { CChar(bitPattern: $0) })
        return buffer
    }
    defer {
        for buffer in storage {
            buffer.deallocate()
        }
    }
    return body(storage.map { UnsafeBufferPointer($0) })
}

private func string(_ data: UnsafePointer<CChar>?, _ size: Int) -> String {
    guard let data else { return "" }
    return String(decoding: UnsafeRawBufferPointer(start: data, count: size), as: UTF8.self)
}

private func request(_ native: lux_http_request) -> LuxHTTPRequest {
    let method: LuxHTTPMethod = switch native.method {
    case UInt32(LUX_HTTP_METHOD_HEAD): .head
    case UInt32(LUX_HTTP_METHOD_POST): .post
    default: .get
    }
    let requestClass: LuxHTTPRequestClass = switch native.request_class {
    case UInt32(LUX_HTTP_REQUEST_MANIFEST): .manifest
    case UInt32(LUX_HTTP_REQUEST_LICENCE): .licence
    case UInt32(LUX_HTTP_REQUEST_INIT): .initialization
    case UInt32(LUX_HTTP_REQUEST_PREFETCH): .prefetch
    default: .media
    }
    let priority: LuxHTTPPriority = switch native.priority {
    case UInt32(LUX_HTTP_PRIORITY_LOW): .low
    case UInt32(LUX_HTTP_PRIORITY_HIGH): .high
    default: .normal
    }
    let headers = UnsafeBufferPointer(start: native.headers, count: native.header_count).map {
        LuxHTTPHeader(name: string($0.name, $0.name_size), value: string($0.value, $0.value_size))
    }
    return LuxHTTPRequest(
        method: method,
        requestClass: requestClass,
        priority: priority,
        url: string(native.url, native.url_size),
        headers: headers,
        body: native.body.map { Data(bytes: $0, count: native.body_size) } ?? Data(),
        range: native.has_range == 0 ? nil : LuxHTTPByteRange(
            offset: native.range_offset,
            length: native.has_range_length == 0 ? nil : native.range_length
        ),
        includesCredentials: native.include_credentials != 0,
        allowsHTTPSDowngrade: native.allow_https_downgrade != 0,
        maximumRedirects: Int(native.max_redirects),
        connectTimeout: .milliseconds(Int64(native.connect_timeout_ms))
    )
}

final class HTTPTransportBridge: @unchecked Sendable {
    private let transport: any LuxHTTPTransport
    private let lock = NSLock()
    private var open: Set<lux_http_handle> = []
    private var tasks: [lux_http_handle: any LuxHTTPTask] = [:]

    init(transport: any LuxHTTPTransport) {
        self.transport = transport
    }

    func table() -> lux_http_transport {
        var table = lux_http_transport()
        table.struct_size = UInt32(MemoryLayout<lux_http_transport>.size)
        table.user_data = Unmanaged.passUnretained(self).toOpaque()
        table.start = { userData, handle, description in
            guard let userData, let description else { return }
            HTTPTransportBridge.from(userData).start(handle, request(description.pointee))
        }
        table.cancel = { userData, handle in
            guard let userData else { return }
            HTTPTransportBridge.from(userData).cancel(handle)
        }
        table.pause = { userData, handle in
            guard let userData else { return }
            HTTPTransportBridge.from(userData).task(handle)?.pause()
        }
        table.resume = { userData, handle in
            guard let userData else { return }
            HTTPTransportBridge.from(userData).task(handle)?.resume()
        }
        table.release = { userData in
            guard let userData else { return }
            Unmanaged<HTTPTransportBridge>.fromOpaque(userData).release()
        }
        return table
    }

    func ended(_ handle: lux_http_handle) {
        let task = lock.withLock {
            open.remove(handle)
            return tasks.removeValue(forKey: handle)
        }
        withExtendedLifetime(task) {}
    }

    private static func from(_ userData: UnsafeMutableRawPointer) -> HTTPTransportBridge {
        Unmanaged<HTTPTransportBridge>.fromOpaque(userData).takeUnretainedValue()
    }

    private func start(_ handle: lux_http_handle, _ request: LuxHTTPRequest) {
        lock.withLock { _ = open.insert(handle) }
        let task = transport.start(request, exchange: LuxHTTPExchange(handle: handle, bridge: self))
        lock.withLock {
            if open.contains(handle) {
                tasks[handle] = task
            }
        }
    }

    private func task(_ handle: lux_http_handle) -> (any LuxHTTPTask)? {
        lock.withLock { tasks[handle] }
    }

    private func cancel(_ handle: lux_http_handle) {
        let task = lock.withLock {
            open.remove(handle)
            return tasks.removeValue(forKey: handle)
        }
        task?.cancel()
    }
}
