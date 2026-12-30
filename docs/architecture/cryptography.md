# Cryptography inventory

This inventory records cryptography used by Lux code and the cryptographic work
described by its architecture. It distinguishes implemented code paths from
planned platform integrations; an architecture entry is not evidence that the
feature is shipped.

## Network protection

| Use | Algorithm and key size | Where implemented | Post-quantum status |
|-----|------------------------|------------------|---------------------|
| Desktop TLS key exchange | `X25519MLKEM768`: X25519 with ML-KEM-768 (FIPS 203, NIST security category 3); classical fallback groups are X25519, P-256 and P-384 | libcurl with OpenSSL on Linux and macOS; OpenSSL is pinned to 3.5.4 in the vcpkg overlay. The `network.tls.post_quantum` setting defaults to `prefer`; `off` offers only classical groups and `require` permits only the hybrid group | Hybrid key establishment protects captured traffic against future quantum decryption, assuming ML-KEM remains secure. Classical groups are vulnerable to a sufficiently capable quantum computer. TLS 1.3 is required for the hybrid group; TLS 1.2 remains the minimum in `prefer` and `off`. |
| TLS server authentication | X.509 certificates with the signature and public-key algorithms selected by the TLS backend and trusted certificate store | The operating-system trust store through libcurl/OpenSSL on desktop; platform TLS stacks on Apple and web | Current public-key signatures, including RSA and elliptic-curve signatures, are not post-quantum. Hybrid key exchange does not make certificate authentication post-quantum. |
| TLS traffic encryption and transcript hashing | Backend-negotiated TLS cipher suites, commonly AES-GCM or ChaCha20-Poly1305, with SHA-256 or SHA-384 in the TLS 1.3 key schedule | TLS backend: OpenSSL on Linux/macOS desktop, URLSession on Apple and the browser for web `fetch` | Symmetric encryption and SHA-2 are not subject to Shor's public-key break. NIST says existing AES-128/192/256 applications may continue and that it will issue transition guidance for symmetric algorithms and hash functions when a need is foreseeable. Lux does not plan a separate AES or SHA-2 migration. |

`prefer` configures the OpenSSL-backed desktop client to offer
`X25519MLKEM768` before X25519, P-256 and P-384. If the linked libcurl or
OpenSSL lacks the required support, Lux logs the reason and uses classical
groups where the backend permits explicit group selection. `require` fails
with `NetworkTlsPostQuantumRequired` if the hybrid group cannot be enforced or
negotiated. The transport records the negotiated TLS version and group in its
connection metrics and debug log. Windows uses Schannel under ADR-0026 and is
not part of this OpenSSL setting.

Apple URLSession and browser `fetch` negotiate groups through their platform
TLS stack. Lux does not select or override their groups, and this work does not
change those transports. Apple's documentation lists hybrid TLS 1.3 key
exchange by default on iOS 26, iPadOS 26, macOS Tahoe 26 and visionOS 26.
For browser-managed TLS, the published support matrix as of December 2026
lists Chrome 131+ and Edge 131+ on desktop and Android, Firefox 132+ on
desktop and Firefox 145+ on Android. Safari follows the Apple OS versions
above. Chrome, Edge and Firefox on iOS use the iOS networking stack, so the
operating-system version, not the browser version, determines availability.
In every case the server must also support TLS 1.3 and the hybrid group, and
browser or enterprise policy may disable it.

## Media encryption and DRM

| Use | Algorithm and key size | Where implemented | Post-quantum status |
|-----|------------------------|------------------|---------------------|
| HLS `METHOD=AES-128` | AES-128-CBC, 128-bit key and 128-bit IV; PKCS#7 padding | Segment decryption in `umbra/fetch/segment_fetcher.cc`, through the desktop OpenSSL provider's `EVP_aes_128_cbc()` implementation | Symmetric AES remains in use under current NIST guidance; no migration is planned. |
| CENC metadata | `cenc` denotes AES-CTR and `cbcs` denotes patterned AES-CBC. The model stores a 16-byte key ID, IV, subsamples and pattern; the key ID is an identifier, not the secret key. | `penumbra/interface/include/penumbra/interface/encryption_info.h` carries metadata. The native ClearKey backend decrypts `cenc` and `cbcs` samples through the port's AES-128 cipher, which uses OpenSSL `EVP_aes_128_ctr` and `EVP_aes_128_cbc` on desktop; see [ClearKey](clear-key.md). Decryption is not yet wired into playback. | AES is not considered quantum-vulnerable in the same way as public-key key exchange. CENC metadata support alone does not provide key acquisition or decryption. |
| Other DRM systems | Platform-specific systems: EME, MediaDrm/Widevine and FairPlay are architectural targets; Lux does not define their private-key sizes | DRM session interfaces are abstract; the platform/CDM owns licence authentication and content keys. The current desktop capability tests reject CENC and Widevine paths. | Depends on the platform and licence service. Lux cannot claim post-quantum key exchange or signatures for these systems. |

## Hashes and release signatures

| Use | Algorithm and key size | Where implemented or planned | Post-quantum status |
|-----|------------------------|-----------------------------|---------------------|
| Integrity checks for downloaded fixtures and pinned CI tool archives | SHA-256, 256-bit digest | `tools/conformance/assets.py` checks conformance-asset digests; CI workflows verify pinned tool archives | SHA-2 remains approved for current use under NIST's published guidance. A digest check detects changed content but does not authenticate its publisher by itself. |
| RTSP Digest authentication (RFC 7616) | MD5 and SHA-256 digests. MD5 is used only because the protocol requires it for interoperability, and Lux prefers SHA-256 when the server offers both. | `CryptoProvider::ComputeHash` in `penumbra/interface/include/penumbra/interface/crypto_provider.h`, reached from `penumbra/protocol/rtsp_auth.cc` through the protocol's `DigestHasher` interface, which `penumbra/desktop/internal_include/penumbra/desktop/crypto_digest_hasher.h` adapts. The desktop provider implements it with OpenSSL `EVP_Digest` in `penumbra/desktop/openssl_crypto_provider.cc`. Apple, Android and web serve no RTSP source, so their providers keep the default, which reports no hash capability. See [ADR-0066](../adr/0066-compute-rtsp-digest-hashes-through-the-crypto-provider.md). | MD5 is broken for collision resistance, and Digest authentication offers no confidentiality. Neither is a post-quantum concern; The desktop RTSP path does not support TLS, so the Digest exchange is not encrypted in Lux. |
| Theme bundle signatures | Sigstore keyless signatures ([ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md)): ECDSA P-256 signing certificates under an ECDSA P-384 authority, certificate timestamps in ECDSA P-256, Rekor checkpoints in ECDSA P-256 or Ed25519, RFC 3161 timestamps in ECDSA P-384 over SHA-256, and a SHA-256 digest of the bundle. Lux holds no signing key. An RSA authority or log is not evaluated. | Offline verification in `umbra::theme` ([theme signatures](theme-signatures.md)), in builds with `LUX_THEME_SIGNATURES=ON`, through the signature verification that `CryptoProvider` offers (next row). Official themes are not signed yet (#1773), and the production trust snapshot is #1772. | Not post-quantum. The public Sigstore instance offers no ML-DSA signature. ADR-0069's migration path is a second, ML-DSA (FIPS 204) signature from the release workflow on official bundles and trust snapshots, required together with the first, once `CryptoProvider` verifies ML-DSA; a separate ADR settles where its key is kept. Sigstore's separate post-quantum instance, planned for the middle of 2027, is compared with it then. A forged signature can only mislead about a theme's publisher, because validation does not depend on it. |
| Signature verification in `CryptoProvider` (port contract 28, #1769, and 52, #1771) | ECDSA P-256 with SHA-256, ECDSA P-384 with SHA-384 or SHA-256 and Ed25519 (RFC 8032), with keys as DER `SubjectPublicKeyInfo` and ECDSA signatures as strict DER; the SHA-384 digest through `ComputeHash` | `CryptoProvider::VerifySignature` and `HashAlgorithm::kSha384` in `penumbra/interface/include/penumbra/interface/crypto_provider.h`. The desktop provider implements them with OpenSSL `EVP_DigestVerify` in `penumbra/desktop/openssl_crypto_provider.cc`, and it rejects a key of another type or curve and a signature that is not canonical. The default implementation reports `kUnsupported`. No Apple, Android or web `CryptoProvider` exists yet; each gets the capability when it is written, as [the provider plans](#signature-test-vectors-and-provider-plans) below set out. | Not post-quantum: these are the signatures Shor's algorithm breaks. They are used only to check the publisher of a theme, so a forged one cannot change what a validated bundle may do. ML-DSA (FIPS 204) joins the interface when ADR-0069's second signature is built. |
| Release artefact signing | No Lux release-signing algorithm is implemented yet. ADR-0041 plans GPG for Maven and Apple signing/notarisation; it does not select a signature algorithm or key size. | Release automation and signed artefacts remain planned before 1.0.0; archives are currently described as unsigned. | ADR-0041 follow-up: evaluate ML-DSA (FIPS 204) when release tooling supports it. The parameter set and migration trigger are not yet selected. |

Appendix A of the [NIST SP 800-131A Rev. 3 draft](https://nvlpubs.nist.gov/nistpubs/SpecialPublications/NIST.SP.800-131Ar3.ipd.pdf#page=50)
states that applications may continue to use AES with 128-, 192- or 256-bit
keys and that NIST and the CMVP will provide guidance on symmetric algorithms
and hash functions when a transition need is foreseeable. This is different from
public-key key establishment and signatures, for which NIST has published
post-quantum standards and a transition plan in
[NIST IR 8547](https://www.nist.gov/publications/transition-post-quantum-cryptography-standards).

## Signature test vectors and provider plans

The signature verification is tested against the SHA-384 vectors of FIPS 180-4 and against the
[Wycheproof](https://github.com/C2SP/wycheproof) vectors (Apache-2.0) for ECDSA P-256 with SHA-256 (484 cases),
ECDSA P-384 with SHA-384 (504 cases), ECDSA P-384 with SHA-256 (472 cases) and Ed25519 (210 cases), taken from
commit `cb2308fa39a7451e03405ef4796d62dc9924d82d` of the `testvectors_v1` directory.
`tools/crypto/wycheproof_fixtures.py` reduces the four JSON files to `test/fixtures/crypto/wycheproof_signatures.txt`: a `G` line carries an algorithm and
a DER public key, and each `T` line after it carries a test number, the expected result (`valid`, `invalid` or
`acceptable`), the message and the signature in hexadecimal, with `-` for an empty value. A provider must verify every
`valid` case and reject every `invalid` one; an `acceptable` case may go either way, but never crash.
Each provider that implements `VerifySignature` runs the same file in its own tests.

The platform providers are planned on the platform's own primitives. Apple uses CryptoKit, whose `P256.Signing`, `P384.Signing` and `Curve25519.Signing` verify these schemes; P-384 over SHA-256 goes through `isValidSignature(_:for:)` with a SHA-256 digest. Web and Android name the hash apart from the curve, so that pairing needs nothing more there. Web uses `crypto.subtle.verify`, which covers ECDSA P-256 and P-384 everywhere and Ed25519 where the browser implements it; a browser without Ed25519 answers `kUnsupported`. Android uses `java.security.Signature`, which verifies ECDSA on every supported API level but guarantees Ed25519 only from API 33, while Lux supports API 28. How Android verifies Ed25519 on API 28 to 32 is an open maintainer decision (148): either ship the pinned OpenSSL `libcrypto` in Android builds that enable `LUX_THEME_SIGNATURES`, or make theme-signature verification need API 33. Until it is settled the Android provider is not written. Rekor version 2 signs its checkpoints with Ed25519, so a provider without Ed25519 reports a theme signed through such a log as `unverified` with the reason `unsupported`.

## Platform support references

- [Apple: Prepare your network for quantum-secure encryption in TLS](https://support.apple.com/en-us/122756)
- [Microsoft: Browsers and Post-Quantum Cryptography](https://techcommunity.microsoft.com/blog/post-quantum-crypto-tech-blog/browsers-and-post-quantum-cryptography/4579454)
- [Mozilla: Firefox 132 release notes](https://www.mozilla.org/en-US/firefox/132.0/releasenotes/)
- [OpenSSL 3.5: `SSL_get0_group_name`](https://docs.openssl.org/3.5/man3/SSL_get0_group_name/)
- [libcurl: `CURLOPT_SSL_EC_CURVES`](https://curl.se/libcurl/c/CURLOPT_SSL_EC_CURVES.html)
- [ADR-0026: Network stack and HTTP transport](../adr/0026-network-stack-and-http-transport.md)
- [ADR-0041: Releases and package publication](../adr/0041-releases-and-package-publication.md)
