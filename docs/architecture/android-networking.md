# Android networking

The Android HTTP transport implements the Penumbra `HttpTransport` interface (see
[port-contract.md](port-contract.md)) over the platform's own network stacks, as
[ADR-0026](../adr/0026-network-stack-and-http-transport.md) chooses. It lives in `penumbra/android/`. No Android port
hands it to the player yet; that wiring arrives with the port.

## Parts

| Part | Role |
|------|------|
| `android_http_transport.cc` | Portable C++: request validation, cleartext policy, redirects, pause and resume, cancellation and `Stop()`. It builds and runs its tests on the host against a fake stack. |
| `http_stack.h` | The seam between the transport and a platform stack. A stack opens one exchange per hop and never follows redirects itself. |
| `jni_http_stack.cc` | The stack over JNI, built only for Android. |
| `src/main/kotlin/cat/lux/penumbra/net/` | The `HttpEngine` and `HttpURLConnection` exchanges, and the network monitor. |

## Stacks

`CreateJniHttpStack` takes a kind:

- `kAuto` uses `HttpEngine` on API 34 and later, and on API 31 and later with SDK extension 7. Otherwise it uses
  `HttpURLConnection`.
- `kHttpEngine` fails where `HttpEngine` is missing.
- `kUrlConnection` always uses `HttpURLConnection`.

Cronet from Google Play Services, which ADR-0026 places between the two, is not included. Its client library ships
under the Android Software Development Kit licence, which the licence policy
([ADR-0014](../adr/0014-dependency-and-licensing-policy.md)) does not allow without a recorded
decision. Devices without `HttpEngine` therefore use `HttpURLConnection`.

## Security and proxies

Both stacks use the platform's trust store and follow the app's Network Security Config, including user-added
certificate rules, and the system proxy. Neither stack keeps a response cache.

The transport asks `NetworkSecurityPolicy` about every `http` URL, including each redirect target, before opening it.
A forbidden host fails with `PERMISSION_DENIED` and names the host and the network security configuration.

Cookies differ by stack. `HttpURLConnection` uses any `java.net.CookieHandler` the app installs for the whole
process. Lux installs none.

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

Host tests cover the transport against a fake stack and run the shared transport conformance suite:

```sh
ctest --preset debug -R 'penumbra_(android_test|conformance\.android)'
```

The `penumbra-network-tests` Gradle module under `test/penumbra_android/instrumented/` runs the conformance suite, the
data-source contract tests, and the cleartext, TLS, proxy and network-change cases on emulators, against a server in
the test process. The `android-emulator` job runs it. On an image that cannot move to another network, the
network-change case reports itself as skipped.
