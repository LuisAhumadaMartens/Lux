# 0066 — Compute RTSP Digest hashes through the crypto provider

- **Status:** Accepted
- **Date:** 2026-12-16
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1506

## Context

RTSP Digest authentication (RFC 7616) needs MD5 and SHA-256. `penumbra/protocol/digest_hash.cc` implemented both by
hand. Every other cryptographic primitive in Lux comes from OpenSSL or a platform stack, and the OpenSSF Best
Practices criterion `crypto_call` says a project whose purpose is not cryptography should call software designed for
it. The `penumbra_protocol` library is a pure state machine that [ADR-0027](0027-protocol-scope-and-url-resolution.md) and the layering allowlist limit to the standard
library, and the port contract already has a crypto capability, `CryptoProvider`, which the port exposes through
`Port::GetCryptoProvider` and which the desktop port serves with OpenSSL.

## Decision drivers

- No hand-written hash may remain in Penumbra or Umbra.
- The protocol library keeps its sans-IO shape and links and includes nothing but the standard library.
- Ports that serve no RTSP source must need no code.
- A port without the capability must fail visibly, never fall back to a private hash.

## Considered options

1. **Link OpenSSL into `penumbra_protocol`.** Calls the library directly, but ties a portable library to one backend,
   gives Apple, Android and web nothing to override and breaks the layering rule for the component.
2. **Add a hash to `CryptoProvider` and inject it into the protocol library through a small protocol-owned
   interface.** One more optional method on the contract that already carries AES. The component declares
   `DigestHasher` and the port adapts its provider to it.
3. **A hash interface inside `penumbra_protocol` only.** Avoids a contract change, but leaves each port to invent its
   own source of hashes beside the crypto capability the contract already owns.

## Decision

Chosen option: **add a hash to `CryptoProvider`**, because the contract already names the platform's cryptography and
the port already owns the provider.

- `penumbra::HashAlgorithm` has `kMd5` and `kSha256`. `CryptoProvider::ComputeHash(algorithm, data)` returns the digest
  in a `CryptoResult` and has a default that reports `ok` false. The change raises `penumbra::kApiVersion` to 26.
- `penumbra::protocol::DigestHasher` is the component's own one-method interface, and `RtspClientConfig::digest_hasher`
  carries it into `RtspAuthenticator`. The desktop RTSP provider receives the port's `CryptoProvider` through
  `RtspProviderOptions::crypto` and wraps it in `CryptoDigestHasher`, which implements `DigestHasher`.
- When a Digest challenge arrives and the hasher is null or cannot hash, the client fails with
  `RtspErrorKind::kUnauthorized` and sends nothing more. Basic authentication needs no provider.
- `digest_hash.cc` and its header are deleted. The RFC 1321, FIPS 180 and RFC 2617 and 7616 vectors now run against the
  OpenSSL provider, and the protocol tests use a fake hasher to check what is hashed and in which order.

## Consequences

**Positive**
- `crypto_call` is Met and the project keeps one place that names its cryptography.
- A future Apple or Android RTSP source supplies hashes through `CommonCrypto` or `MessageDigest` without touching the
  protocol library.

**Negative / costs**
- The contract version changes and each port that serves RTSP carries a small adapter.
- A port with RTSP and no provider cannot answer a Digest challenge.

**Follow-ups**
- An Apple or Android RTSP source implements `ComputeHash` in its provider.

## References

- [RFC 7616](https://www.rfc-editor.org/rfc/rfc7616) and [RFC 2617](https://www.rfc-editor.org/rfc/rfc2617)
- [Cryptography inventory](../architecture/cryptography.md)
- [Port contract](../architecture/port-contract.md)
