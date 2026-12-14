# ClearKey and CENC sample decryption

[ADR-0005](../adr/0005-drm-scope.md) puts ClearKey with CENC `cenc` and `cbcs` in scope so that the whole DRM path can be
tested without a commercial key system. This page describes the native ClearKey backend in `umbra/drm/clear_key.*` and
the sample decryption in `umbra/drm/sample_decryption.*`. Both are internal to Umbra and are not part of the installed
API.

## Backend

`ClearKeyBackend` is a `Backend` for the `org.w3.clearkey` key system. It follows the
[W3C EME ClearKey](https://www.w3.org/TR/encrypted-media/#clear-key) formats:

- **Init data:** `keyids` JSON (`{"kids":[...]}`) and `cenc` init data. For `cenc`, only key IDs from `pssh` boxes
  with the Common system ID (`1077efecc0b24d02ace33c1e52e2fb4b`) are used. Other systems' boxes are ignored. `skd` init
  data is not supported. A request names at most 256 key IDs, and repeated IDs are sent once.
- **Licence request:** `GenerateRequest` sends one `license-request` message,
  `{"kids":["<base64url>",...],"type":"temporary"}`.
- **Licence:** `Update` takes a JWK set. Each key needs `"kty":"oct"` and 16-byte `kid` and `k` values in unpadded URL-safe Base64.
  Each key becomes `usable`.
- **Sessions:** only temporary sessions are supported. Closing a session frees the keys that no other session holds.

Key material is wiped when it is no longer needed: the decoded keys, the licence buffer after parsing and the gathered
sample bytes after decryption.

A malformed licence fails with `DrmLicenseResponseInvalid`. Unusable init data, a persistent session or a port with no
AES cipher fails with `DrmConfigurationUnsupported`.

## Decryption

`ClearKeyBackend::Decrypt` decrypts one sample in place from its `EncryptionInfo`. It returns `NotFound` when no
session holds the sample's key.

- **`cenc`:** AES-128-CTR. The 8-byte IV is padded with zeros to a 16-byte counter (a 16-byte IV is used as it is). The
  counter runs on across all the encrypted ranges of the sample.
- **`cbcs`:** AES-128-CBC with the constant IV, restarted at every subsample. Within a subsample the crypt:skip pattern
  selects the encrypted 16-byte blocks, and the CBC chain runs on across them. The last run holds as many blocks as
  remain, up to the crypt count. A trailing partial block is clear. With no pattern, or a 0:0 pattern, every whole block
  is encrypted.

The AES work is done by the port through `CryptoProvider::CreateAes128Cipher` (port contract version 20). On desktop it
uses OpenSSL's `EVP_aes_128_ctr` and `EVP_aes_128_cbc`. A port without a cipher cannot decrypt CENC samples.

## Tests

- `test/umbra/drm/clear_key_test.cc` checks the formats, the session lifecycle and the counter, pattern and IV rules
  against a toy cipher.
- `penumbra/desktop/openssl_crypto_provider_test.cc` checks the desktop cipher against the NIST SP 800-38A CTR and CBC
  vectors.
- `test/penumbra_desktop/clear_key_decryption_test.cc` decrypts the `cenc_video.mp4`, `cbcs_video.mp4` and
  `cbcs_audio.m4a` fixtures with the fixture key. The `cenc` and `cbcs` videos come from the same source, so their
  decrypted samples must match byte for byte, including the clear lead of the `cbcs` file.

## Not yet done

Decryption is not yet wired between the demuxer and the decoders, and there is no `drm.clearkey.keys` setting. HLS
`SAMPLE-AES` in MPEG-TS, the other native ports and the web build through EME (#239) are also still to do.
