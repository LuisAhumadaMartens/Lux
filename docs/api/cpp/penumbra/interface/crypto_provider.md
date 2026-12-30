\file penumbra/interface/crypto_provider.h
Platform capability for cryptography: AES-128 decryption, with incremental CBC for HLS segments and raw CTR and CBC for CENC samples, MD5, SHA-256 and SHA-384 digests, and signature verification for ECDSA P-256, ECDSA P-384 and Ed25519.

\struct penumbra::CryptoResult
The output and success state of one cryptographic operation.

\var penumbra::CryptoResult::bytes
Bytes produced by the operation: plaintext for decryption, the digest for hashing.

\var penumbra::CryptoResult::ok
Whether the operation succeeded.

\enum penumbra::HashAlgorithm
Digest algorithms a provider can compute.

\var penumbra::HashAlgorithm::kMd5
MD5 (RFC 1321), a 16-octet digest. Only RTSP Digest authentication uses it, because the protocol requires it for interoperability.

\var penumbra::HashAlgorithm::kSha256
SHA-256 (FIPS 180-4), a 32-octet digest.

\var penumbra::HashAlgorithm::kSha384
SHA-384 (FIPS 180-4), a 48-octet digest.

\enum penumbra::SignatureAlgorithm
Signature schemes a provider can verify. Each one fixes the key type, the hash and the signature encoding.

\var penumbra::SignatureAlgorithm::kEcdsaP256Sha256
ECDSA over NIST P-256 with SHA-256. The key is a DER `SubjectPublicKeyInfo` and the signature a DER `Ecdsa-Sig-Value`.

\var penumbra::SignatureAlgorithm::kEcdsaP384Sha384
ECDSA over NIST P-384 with SHA-384. The key is a DER `SubjectPublicKeyInfo` and the signature a DER `Ecdsa-Sig-Value`.

\var penumbra::SignatureAlgorithm::kEd25519
Ed25519 (RFC 8032, pure mode). The key is a DER `SubjectPublicKeyInfo` and the signature is the 64 octets of R followed by S.

\var penumbra::SignatureAlgorithm::kEcdsaP384Sha256
ECDSA over NIST P-384 with SHA-256, as a Sigstore timestamp authority signs. The key is a DER `SubjectPublicKeyInfo` and the signature a DER `Ecdsa-Sig-Value`.

\enum penumbra::SignatureVerdict
The outcome of one signature verification.

\var penumbra::SignatureVerdict::kValid
The signature verifies over the message under the key.

\var penumbra::SignatureVerdict::kInvalidSignature
The key is usable but the signature does not verify: it is wrong, malformed, truncated or not in the canonical encoding.

\var penumbra::SignatureVerdict::kInvalidKey
The key cannot be used with the algorithm: it is not a single well-formed `SubjectPublicKeyInfo`, or it has another type or curve.

\var penumbra::SignatureVerdict::kUnsupported
The provider cannot verify with this algorithm. The default implementation always reports it.

\class penumbra::Aes128CbcDecryptor
Incremental AES-128-CBC decryption with PKCS#7 padding validation.

\fn virtual penumbra::CryptoResult penumbra::Aes128CbcDecryptor::Update(std::span<const std::uint8_t> ciphertext)
Decrypts ciphertext blocks and returns plaintext that is safe to consume before final padding validation. Callers must not expose the final media until `Finalize` succeeds.

\fn virtual penumbra::CryptoResult penumbra::Aes128CbcDecryptor::Finalize()
Validates and removes PKCS#7 padding, returning the remaining plaintext or an error.

\class penumbra::Aes128Cipher
A raw AES-128 cipher bound to one key, used to decrypt CENC `cenc` and `cbcs` samples. Each call starts from the counter or IV it is given and keeps no state between calls.

\fn virtual bool penumbra::Aes128Cipher::DecryptCtr(std::span<const std::uint8_t> counter, std::span<const std::uint8_t> input, std::span<std::uint8_t> output)
Decrypts `input` into `output` in AES-128-CTR mode, starting from the 16-octet `counter`. The two spans have the same size and may be the same memory. Returns `false` when the sizes are wrong or the cipher fails.

\fn virtual bool penumbra::Aes128Cipher::DecryptCbc(std::span<const std::uint8_t> iv, std::span<const std::uint8_t> input, std::span<std::uint8_t> output)
Decrypts `input` into `output` in AES-128-CBC mode without padding, starting from the 16-octet `iv`. The size is a multiple of 16 octets, both spans have the same size and they may be the same memory. Returns `false` otherwise or when the cipher fails.

\class penumbra::CryptoProvider
Optional platform capability for AES-128 decryption, digests and signature verification.

\fn virtual std::unique_ptr<penumbra::Aes128CbcDecryptor> penumbra::CryptoProvider::CreateAes128CbcDecryptor(std::span<const std::uint8_t> key, std::span<const std::uint8_t> iv)
Creates a decryptor for a 16-octet key and 16-octet IV. Unsupported ports return `Unimplemented`.

\fn virtual std::unique_ptr<penumbra::Aes128Cipher> penumbra::CryptoProvider::CreateAes128Cipher(std::span<const std::uint8_t> key)
Creates a raw AES-128 cipher for a 16-octet key. The default returns null, which means the port cannot decrypt CENC samples.

\fn virtual penumbra::CryptoResult penumbra::CryptoProvider::ComputeHash(penumbra::HashAlgorithm algorithm, std::span<const std::uint8_t> data)
Computes the digest of `data` in one call. The default returns a result with `ok` false, which means the port has no digest capability and RTSP Digest authentication cannot answer a challenge.

\fn virtual penumbra::SignatureVerdict penumbra::CryptoProvider::VerifySignature(penumbra::SignatureAlgorithm algorithm, std::span<const std::uint8_t> public_key, std::span<const std::uint8_t> message, std::span<const std::uint8_t> signature)
Verifies `signature` over `message` under the DER `SubjectPublicKeyInfo` in `public_key`. The message is hashed as the algorithm names. A malformed key, a malformed signature or a key of another type or curve gives a verdict, never a crash. The check is strict: a signature that is not in its canonical encoding does not verify. The default returns `kUnsupported`, which means the port cannot check signatures and a signed theme bundle loads as unverified.
