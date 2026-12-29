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
