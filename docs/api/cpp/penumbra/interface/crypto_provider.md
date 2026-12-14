\file penumbra/interface/crypto_provider.h
Platform capability for AES-128 decryption: incremental CBC for HLS segments and raw CTR and CBC for CENC samples.

\struct penumbra::CryptoResult
The output and success state of one incremental AES-CBC operation.

\var penumbra::CryptoResult::bytes
Decrypted bytes produced by the operation.

\var penumbra::CryptoResult::ok
Whether the operation succeeded.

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
Optional platform capability for AES-128 decryption.

\fn virtual std::unique_ptr<penumbra::Aes128CbcDecryptor> penumbra::CryptoProvider::CreateAes128CbcDecryptor(std::span<const std::uint8_t> key, std::span<const std::uint8_t> iv)
Creates a decryptor for a 16-octet key and 16-octet IV. Unsupported ports return `Unimplemented`.

\fn virtual std::unique_ptr<penumbra::Aes128Cipher> penumbra::CryptoProvider::CreateAes128Cipher(std::span<const std::uint8_t> key)
Creates a raw AES-128 cipher for a 16-octet key. The default returns null, which means the port cannot decrypt CENC samples.
