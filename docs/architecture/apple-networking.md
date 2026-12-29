# Apple HTTP networking

The Apple Penumbra transport uses an ephemeral `URLSession` configured without a
cookie store or response cache. It delivers each data delegate callback as a
timestamped HTTP chunk. `HttpRequestHandle::Cancel` suppresses future callbacks
immediately, and task suspension supplies the transport pause and resume
operations. URL ranges become `Range` request headers.

The transport reads its platform policy from these shared settings:

| Setting | Default | URLSession behaviour |
|---------|---------|----------------------|
| `network.http.allows_constrained_network_access` | `true` | Permits Low Data Mode routes when enabled. |
| `network.http.allows_expensive_network_access` | `true` | Permits expensive routes, including cellular, when enabled. |
| `network.http.assume_http3_capable` | `false` | Leaves HTTP/3 capability negotiation to URLSession unless enabled. |

The settings use the shared `network.http.*` namespace because ADR-0017
prohibits platform names in setting keys. Their schema availability is limited
to Apple platforms; other platforms ignore them.

URLSession reports task transaction metrics for DNS, connection, TLS and the
negotiated protocol. Chunk arrival times use the monotonic clock at the delegate
handoff.

## Timeouts

The transport enforces no timer of its own. URLSession has no connect-only
control and reports the response only when the first body bytes arrive, so it
cannot tell a slow connection from a slow server. Its request timeout is an idle
timer that keeps running while a task is suspended, which would fail a
progressive download paused on a full read-ahead. The transport therefore sets
both URLSession request timeouts to seven days and ignores the request's
connect timeout, as
[ADR-0026](../adr/0026-network-stack-and-http-transport.md) provides for a stack
without one: the read timeout covers it.

Umbra bounds every request it makes. A byte stream or a fetch waits
`network.http.connect_timeout_ms` plus `network.http.read_timeout_ms` for the
first byte, 30 s by default, and `network.http.read_timeout_ms` for each later
one. A licence exchange applies `drm.license.timeout_ms` to the whole exchange.
Code that uses the transport directly must run its own timer and cancel the
request. A failure that URLSession itself reports as a timeout still gives
`kDeadlineExceeded`.

A fixed transport deadline failed healthy requests. In the iPhone conformance
run, the progressive H.264 and MP3 QuickTime stream stopped at position zero
with `LUX-1001`. One mirror of that file completed TCP and TLS in about a second
and then took between under 1 s and 25 s to send the first byte of a byte range.
The deadline, 10 s by default, cancelled such a request with
`URLSession connect timed out`.

The cost of having no transport deadline is that a host that never answers the
TCP handshake is detected after the first-byte bound and not after the connect
timeout.

## Redirects

The transport follows redirects through the URLSession redirect delegate and
counts them against the request's limit. A redirect over the limit, or one from
HTTPS to HTTP when the request does not allow the downgrade, ends the request
with `kFailedPrecondition` and the message `too many redirects` or
`HTTPS to HTTP redirect refused`. URLSession hands a refused redirect back as
the response, so the transport withholds that head and its body: callers receive
the refusal and never the `3xx` status, which the byte stream provider would
otherwise report as a retryable server failure.

URLSession stops after 20 redirects of its own accord and reports
`NSURLErrorHTTPTooManyRedirects`. That matches the largest value of
`network.http.max_redirects`, and the transport maps it to the same
`too many redirects` refusal.

## Simulator integration suite

`penumbra_apple_http_integration_test` runs on the iOS and tvOS simulators with
the other Apple port tests. It creates the port with `CreateApplePort` and no
injected transport, so every request crosses the real URLSession transport and
the port's byte stream provider. Above the port it assembles the pieces the
player assembles: the idle read guard, the scheme registry, the source resolver
and the byte stream data source for progressive media, and the segment fetcher
with the recovery ladder for adaptive media.

| Case | Layer | Evidence |
|------|-------|----------|
| `206`, a server that ignores ranges, `416` | data source | The bytes read and the `Range` headers in the server log. |
| Redirect limit and HTTPS-to-HTTP refusal | data source and transport | The refusal message, a non-retryable error and the requests the server did not receive. |
| Silent server and stalled body | data source | The network timeout error after the idle read bound, and the cancelled connection. |
| Seek during a response | MP4 demuxer over the data source | A second request at the non-zero byte offset of the seek point, the first connection closed by the client, and only the samples from the seek point delivered afterwards. |
| `503` recovery and `Retry-After` | segment fetcher and recovery ladder | The retry delays, the request times in the server log and the delivered segments. |
| Self-signed certificate | transport, data source and fetcher | `kUnauthenticated` with a `TLS:` message, no retry event and one connection for each attempt. |
| Request timing | transport and fetcher | Ordered request, response and completion times, the connect and TLS phases, chunk arrival times and the fetcher's transfer sample. |

The fixture server, `HttpFixtureServer`, listens on the loopback interface
through Network.framework, with or without TLS. It records each request, lets a
handler send a response in parts, and reports when the client closes the
connection.

### TLS fixture

The tests need one server URLSession trusts and one it does not. A certificate
in the repository would expire and would put a private key under version
control, so `tools/apple/tls_fixture.py` issues new ones for every test run:

- a root certificate, limited by name constraints to `127.0.0.1` and
  `localhost`, whose private key is deleted as soon as it has signed the server
  certificate;
- `trusted.p12`, a server identity issued by that root;
- `untrusted.p12`, a self-signed server identity.

The `penumbra_apple_tls_fixture` test is a CTest fixture that the suite
requires. It runs the tool and adds the root to the trust store of the simulator
that runs the tests, with `xcrun simctl keychain <device> add-root-cert`. The
production trust evaluation is therefore the one under test, and the transport
has no test-only trust option. The fixture exists only when the test launcher is
`xcrun simctl spawn`; the TLS cases are not built otherwise, and the trust store
of the Mac is never changed.

The identities use RSA keys. LibreSSL, which macOS ships as `/usr/bin/openssl`,
writes an elliptic-curve private key without its leading zero bytes, and the
PKCS #12 import on iOS returns no identity for such a key, about once in 256
keys.

Run the suite on a booted simulator with:

```sh
cmake --preset apple-ios-simulator-tests
cmake --build --preset apple-ios-simulator-tests --target penumbra_apple_http_integration_test
ctest --preset apple-ios-simulator-tests -R penumbra_apple_http_integration_test
```

## App Transport Security

`NSAllowsArbitraryLoadsForMedia` applies to media loaded by AVFoundation. It
does not grant clear-text HTTP access to the Lux URLSession transport.
Applications that fetch `http://` media through Lux must add an explicit
App Transport Security exception for the relevant host, or use HTTPS. Keep
exceptions scoped to the hosts and domains that require them; do not enable an
unrestricted arbitrary-loads exception for the player.

For example, an application that must load clear-text media from
`media.example.com` can add this domain exception to its `Info.plist`:

```xml
<key>NSAppTransportSecurity</key>
<dict>
  <key>NSExceptionDomains</key>
  <dict>
    <key>media.example.com</key>
    <dict>
      <key>NSExceptionAllowsInsecureHTTPLoads</key>
      <true/>
    </dict>
  </dict>
</dict>
```
