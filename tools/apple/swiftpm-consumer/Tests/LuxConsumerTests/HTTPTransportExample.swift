import Foundation
import LuxConsumer

final class SessionTransport: LuxHTTPTransport {
    private let session: URLSession

    init(configuration: URLSessionConfiguration = .ephemeral) {
        session = URLSession(configuration: configuration)
    }

    func start(_ request: LuxHTTPRequest, exchange: LuxHTTPExchange) -> any LuxHTTPTask {
        guard let url = URL(string: request.url) else {
            try? exchange.fail(.invalidRequest)
            return SessionTask(task: nil)
        }
        var native = URLRequest(url: url)
        native.httpMethod = request.method == .post ? "POST" : request.method == .head ? "HEAD" : "GET"
        native.httpBody = request.body.isEmpty ? nil : request.body
        for header in request.headers {
            native.setValue(header.value, forHTTPHeaderField: header.name)
        }
        if let range = request.range {
            let end = range.length.map { String(range.offset + $0 - 1) } ?? ""
            native.setValue("bytes=\(range.offset)-\(end)", forHTTPHeaderField: "Range")
        }
        let task = session.dataTask(with: native) { data, response, error in
            guard error == nil, let response = response as? HTTPURLResponse else {
                try? exchange.fail((error as? URLError)?.code == .timedOut ? .timeout : .connection)
                return
            }
            let headers = response.allHeaderFields.map { name, value in
                LuxHTTPHeader(name: "\(name)", value: "\(value)")
            }
            do {
                try exchange.respond(LuxHTTPResponse(
                    status: response.statusCode,
                    headers: headers,
                    finalURL: response.url?.absoluteString,
                    isBuffered: true
                ))
                try exchange.receive(data ?? Data())
                try exchange.finish()
            } catch {
                try? exchange.fail(.connection)
            }
        }
        task.resume()
        return SessionTask(task: task)
    }
}

final class SessionTask: LuxHTTPTask {
    private let task: URLSessionDataTask?

    init(task: URLSessionDataTask?) {
        self.task = task
    }

    func cancel() {
        task?.cancel()
    }

    func pause() {
        task?.suspend()
    }

    func resume() {
        task?.resume()
    }
}
