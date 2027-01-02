# Android networking

The Android HTTP transport implements the Penumbra `HttpTransport` interface (see
[port-contract.md](port-contract.md)) over the platform's `HttpEngine`, with
OkHttp where the platform has none, as
[ADR-0026](../adr/0026-network-stack-and-http-transport.md) chooses. It lives in `penumbra/android/`. The
[Android port](android-port.md) hands it to the player.

## Parts

| Part | Role |
|------|------|
| `android_http_transport.cc` | Portable C++: request validation, cleartext policy, redirects, pause and resume, cancellation and `Stop()`. It builds and runs its tests on the host against a fake stack. |
| `http_stack.h` | The seam between the transport and a platform stack. A stack opens one exchange per hop and never follows redirects itself. |
| `jni_http_stack.cc` | The stack over JNI, built only for Android. |
| `src/main/kotlin/cat/lux/penumbra/net/` | The `HttpEngine` and OkHttp exchanges, and the network monitor. |

## Stacks

`CreateJniHttpStack` takes a kind:

- `kAuto` uses `HttpEngine` on API 34 and later, and on API 31 and later with SDK extension 7. Otherwise it uses
  OkHttp.
- `kHttpEngine` fails where `HttpEngine` is missing.
- `kOkHttp` always uses OkHttp.

Cronet from Google Play Services, which ADR-0026 first placed between the two, is not included. Its client library
ships under the Android Software Development Kit licence, which the licence policy
([ADR-0014](../adr/0014-dependency-and-licensing-policy.md)) does not allow without a recorded decision. Devices
without `HttpEngine`, such as those on Android 9 to 11 and AOSP TVs, therefore use OkHttp.

## The OkHttp client

Each stack owns one client, set up so that it behaves like a single exchange and leaves policy to the transport:

- It speaks HTTP/1.1 only. OkHttp's HTTP/2 shares one flow-control window between the requests on a connection, so a
  paused download could hold up the others.
- It follows no redirect and answers no authentication challenge.
- It has no cookie jar and no response cache.
- It sets the connect timeout of the request and no read, write or call timeout. The transport's caller owns those.
- It hands over a 408 or 503 response at once. OkHttp would otherwise send some of these requests again by itself.
- It turns OkHttp's connection retries off, so a request that fails on a reused connection is reported to Umbra and
  not sent again. Connecting still tries the next address of a host when one cannot be reached.

A request without a `User-Agent` header gets the platform's `http.agent` value. A change of default network closes
the idle connections of the client.

## Security and proxies

Both stacks use the platform's trust store and follow the app's Network Security Config, including user-added
certificate rules, and the system proxy. Neither stack keeps a response cache.

The transport asks `NetworkSecurityPolicy` about every `http` URL, including each redirect target, before opening it.
A forbidden host fails with `PERMISSION_DENIED` and names the host and the network security configuration.

Neither stack keeps or sends stored cookies, and neither consults a `java.net.CookieHandler` the app installs for the
process. A `Cookie` header that the request itself carries is sent, so a server that authenticates media with cookies
needs the explicit setup ADR-0026 describes.

## Redirects

The transport follows redirects itself, so both stacks behave alike. It refuses HTTPS-to-HTTP redirects unless the
request allows them, stops at the request's limit, and drops `Authorization`, `Proxy-Authorization`, `Cookie` and
`Host` when the origin changes.

## Network changes

The stack registers a default-network callback. When a different network becomes the default, every request in
flight fails with `UNAVAILABLE`. Umbra's byte stream treats that as a reconnectable error and resumes from the next
byte, without waiting for the read timeout on a connection that the old network can no longer serve.

- Losing the network alone fails nothing, so retries are not spent while there is nowhere to send them.
- A paused request learns of the change when it resumes.
- The app needs the `ACCESS_NETWORK_STATE` permission. Without it, the stack does not watch the network, and stalled
  requests end at the read timeout.

## Metrics

Chunk arrival times are taken when the stack hands over the bytes. DNS, connect and TLS times are reported as
unknown. `HttpEngine` names a protocol only where one was negotiated, so its cleartext requests report an unknown
protocol.

## Tests

The core Android playback suite holds the second response body of a local audio-only DASH
stream while the first segment plays. It switches the emulator's default network and checks
that the same player load requests the held segment again and reaches the end without a
playback error. The case requires a Wi-Fi or mobile default network that the emulator can
switch.

Host tests cover the transport against a fake stack and run the shared transport conformance suite:

```sh
ctest --preset debug -R 'penumbra_(android_test|conformance\.android)'
```

The `penumbra-network-tests` Gradle module under `test/penumbra_android/instrumented/` runs the conformance suite, the
data-source contract tests, and the cleartext, TLS, proxy and network-change cases on emulators, against a server in
the test process. The `android-emulator` job runs it. On an image that cannot move to another network, the
network-change case reports itself as skipped.

The system clears a proxy in the process some time after the setting changes. The proxy case therefore ends only when
a request to a local server succeeds without the proxy on every stack, so the next case never reaches the stopped
proxy.
