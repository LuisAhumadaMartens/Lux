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

The transport enforces only the connect timeout, as the
[port contract](port-contract.md) requires. URLSession has no connect-only
control, and its request timeout is an idle timer that keeps running while a
task is suspended. A progressive download paused on a full read-ahead would
therefore fail while nothing was wrong. The transport sets both URLSession
request timeouts to seven days and runs its own timer instead:

- The timer covers `network.http.connect_timeout_ms` from the start of the
  request, and again from each redirect.
- It does not expire while the request is paused, and it starts again when a
  paused request resumes.
- It stops when URLSession reports the response. URLSession holds that report
  until the first body bytes arrive, so the bound includes the wait for them.

After the response, Umbra's idle-read timer, `network.http.read_timeout_ms`, is
the only limit on a silent transfer.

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
