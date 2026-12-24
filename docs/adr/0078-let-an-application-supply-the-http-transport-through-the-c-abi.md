# 0078 — Let an application supply the HTTP transport through the C ABI

- **Status:** Accepted
- **Date:** 2026-12-23
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #209

## Context

[#209](https://github.com/LuisAhumadaMartens/Lux/issues/209) asks for a Penumbra registration hook, so that an app can
swap platform services such as its network stack. The Penumbra port contract
([ADR-0016](0016-penumbra-port-contract.md)) is C++ with no stable binary ABI and is not installed. SDKs reach the
engine only through the public C ABI, and Swift imports that C module without C++ interop
([ADR-0038](0038-sdk-bindings-through-a-public-c-abi.md)). The C ABI creates its player with the port's own services
and offers no way to replace one.

Every port already builds its HTTP and HTTPS byte stream and hands Umbra its loader from one
`HttpTransport` ([ADR-0026](0026-network-stack-and-http-transport.md)), so replacing that one object replaces the
network stack for manifests, segments, licences and text tracks.

## Decision drivers

- An application written in Swift, C or Kotlin can implement the service.
- No C++ type, Abseil type or port internal crosses the public boundary.
- The application's stack cannot be bypassed silently, and a security setting cannot be weakened silently.
- Further services can be added without a new way of creating players.

## Considered options

1. **Expose the Penumbra C++ port interfaces** as installed headers. Rejected: it gives up the freedom of the
   contract to change, needs Abseil and a shared toolchain, and Swift cannot implement it.
2. **A process-wide registration call.** Rejected: services belong to a player instance.
3. **A function table in the player configuration**, with calls that deliver the response. Chosen.
4. **Replace the loader inside Umbra only.** Rejected: the port's byte stream would keep its own stack.

## Decision

`lux_player_config` gains a trailing `http_transport` pointer to a `lux_http_transport` table, and the ABI gains
`lux_http_request_respond`, `_receive`, `_finish` and `_fail`. The contract is in the
[C ABI reference](../api/cpp/lux/c_api.md). A later service appends its own field to the configuration.

The C ABI adapts the table to `penumbra::HttpTransport` and passes it to the port as `penumbra::PortServices`, a
new argument of `CreateDefaultPort`, which raises `penumbra::kApiVersion`. A port given a transport uses it wherever it
would have used its own.

- **Threads.** The adapter calls `start` from a later control task, never from inside `Start`, so a stack may answer
  synchronously. Deliveries are accepted on any thread. Work that only a drain can run now raises the notify hook.
- **Handles.** A request is a process-unique number. Delivery to an ended request returns
  `LUX_STATUS_INVALID_HANDLE`, so a late answer is harmless.
- **No bypass.** The Apple port offers no URL player while a transport is registered, because AVFoundation loads
  with its own stack.
- **No downgrade.** A response that moved an HTTPS request to another scheme is refused when the request did not
  allow it. While `network.tls.post_quantum` is `require`, requests fail with the post-quantum error instead of
  reaching a stack whose key exchange Umbra cannot see.

In Swift, `LuxPlayer(httpTransport:)` takes a `LuxHTTPTransport`.

## Consequences

- An application's stack sees every request header, including credentials, and owns certificate checks, proxies,
  cookies and redirects.
- The ports' own options for connect and read timeouts reach the stack only as the request's connect timeout.
  Umbra's idle read timeout still cancels a silent request.
- An application with its own stack cannot use AirPlay through the URL player.
- Bandwidth estimates are as good as the delivery timing. A stack that buffers bodies says so.
