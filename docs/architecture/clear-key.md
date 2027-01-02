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

## Keys set in the player

The integrator can give the player ClearKey keys directly with the `drm.clearkey.keys` setting, without a licence
server. Each entry is a 32-digit hex key ID and a 32-digit hex key joined by a colon. The player reads the setting at
load, builds a `ClearKeyBackend` holding those keys, and decrypts every encrypted sample as it leaves the sample store,
before it reaches the port. A decrypted sample carries no `EncryptionInfo`, so the port sees clear media.

Keys set this way are not tied to a session and stay until the next load. A malformed list, more than 256 keys, or a
port without a cipher stops playback with `kDrmConfigurationUnsupported` on the first encrypted sample. A sample whose
key is not in the list fails with `kDrmBackendOperationFailed`. The desktop port provides the OpenSSL cipher, so this
works on Linux, macOS and Windows.

## Keys from a licence server

When `drm.clearkey.keys` is empty and `drm.servers.org_w3_clearkey` names a licence server, the player fetches ClearKey
keys itself at load. `MakeManagedClearKeyDecryptor` pairs a `ClearKeyBackend` with a `LicenseExchange` configured from
the `drm.license.*` and `network.retry.*` settings, and gives the sample store a key gate.

The gate lets an encrypted sample out of the store only once its key is in the backend. The first sample with an unknown
key opens a temporary session for that key ID, posts the `keyids` request to the server and holds the track. Later
samples with the same key wait without a second request. When the licence is applied, the player serves the waiting
grants again and the samples are decrypted as with keys set in the player. Clear samples are never held.

A refused or failed request stops playback with the licence error from the exchange, such as 5001 `DrmLicenseDenied`
or 5006 `DrmLicenseRequestFailed`. A licence that lacks the requested key fails with 5008 `DrmLicenseResponseInvalid`,
and a stream naming more than 256 key IDs with `kDrmConfigurationUnsupported`. Only the first failure is reported.
Keys set in `drm.clearkey.keys` take precedence, so no request is made when that setting holds keys.

## Diagnostics and crash reports

Keys stay out of what the player reports, whether they come from the setting or from a licence reply. That covers the
log and trace sinks, the engine log, the trace buffer, playback evidence, the port's output on standard error, media
errors, warnings, DRM events and the errors that refused settings return. Errors name a refused key by its position in
the list, never by its value.

Lux has no crash-reporting integration: it installs no crash handler and sends no report anywhere. What a host can
attach to its own report is what the player hands it, listed above. This does not reach the host's memory. The settings
store holds the text of `drm.clearkey.keys` while the player lives, so a crash reporter that captures process memory can
capture those keys. Use a licence server, not the setting, wherever that matters.

## Tests

- `test/umbra/drm/clear_key_test.cc` checks the formats, the session lifecycle and the counter, pattern and IV rules
  against a toy cipher. It also checks the `drm.clearkey.keys` format, that set keys outlive licence sessions, and the
  sample decryptor the player uses.
- `test/umbra/pipeline/playback_state_machine_test.cc` checks that encrypted samples are decrypted before they are
  written to the port, that a decryption failure is a fatal DRM error, and that the key gate holds samples until a key
  arrives.
- `test/umbra/drm/managed_clear_key_test.cc` checks that each key is requested once, that a licence releases the held
  samples, and that a refused licence or one without the requested key is reported once.
- `test/umbra/pipeline/sample_store_test.cc` checks that a gated read stops at the first held sample and resumes there.
- `penumbra/desktop/openssl_crypto_provider_test.cc` checks the desktop cipher against the NIST SP 800-38A CTR and CBC
  vectors.
- `test/penumbra_desktop/clear_key_decryption_test.cc` decrypts the `cenc_video.mp4`, `cbcs_video.mp4` and
  `cbcs_audio.m4a` fixtures with the fixture key. The `cenc` and `cbcs` videos come from the same source, so their
  decrypted samples must match byte for byte, including the clear lead of the `cbcs` file.
- `test/penumbra_desktop/clear_key_redaction_test.cc` plays the `cenc` and `cbcs` videos in the desktop player, with
  the key in the setting and then from a licence server on the loopback interface, and checks that both decode to the
  same frames. It searches everything the player reported for the key as raw bytes, hexadecimal and base64, including
  after refused settings and refused licence replies. It is built when the patent-covered FFmpeg decoders are.

## Not yet done

Licence requests are made per key ID as samples need them, not from `pssh` boxes or `encrypted` events ahead of time,
so the first sample of each key waits for one round trip. There is no C ABI surface for licence hooks or manual
licence handling yet (#235). The Android and Apple ports, which have no cipher yet, are also still to do.

## HLS SAMPLE-AES elementary streams

`umbra::drm::DecryptHlsSampleAes` decrypts the elementary streams of HLS `SAMPLE-AES` in MPEG-TS and packed audio, as
Apple's *MPEG-2 Stream Encryption Format for HTTP Live Streaming* describes. It takes one PES payload or access unit
and returns the clear bytes.

- H.264: only NAL units of type 1 and 5 longer than 48 bytes are protected. Emulation prevention bytes are removed
  first; the first 32 bytes stay clear, then one 16-byte block in every ten is AES-128-CBC encrypted, and the IV is
  reset for each NAL unit. The output keeps the emulation prevention of the original stream.
- AAC in ADTS: the ADTS header and the next 16 bytes stay clear, every whole 16-byte block after them is encrypted, and
  the trailing partial block stays clear. The IV is reset for each ADTS frame.
- AC-3: the first 16 bytes of each syncframe stay clear and the IV is reset for each syncframe.
- Enhanced AC-3: as AC-3, but the CBC chain continues across the syncframes of one audio frame, which is the payload
  passed in.

`test/umbra/drm/hls_sample_aes_test.cc` encrypts generated access units with a toy block cipher and checks that they
decrypt back to their clear bytes.

In MPEG-TS segments the fetcher fetches the identity key and hands it, with the segment's IV, to the adaptive source
alongside the segment bytes. The adaptive source creates an `Aes128Cipher` from the port's crypto provider and gives the
`TsDemuxer` a PES decryptor for that segment. The demuxer recognises the SAMPLE-AES stream types (0xDB for H.264, 0xCF
for AAC in ADTS, 0xC1 for AC-3 and 0xC2 for Enhanced AC-3) and decrypts each PES payload before it parses it. A
SAMPLE-AES stream without a key, a port without a cipher, or a decryption failure stops playback with an error.

Packed audio segments (AAC in ADTS, AC-3 and Enhanced AC-3) work the same way: the adaptive source gives the
`PackedAudioDemuxer` a frame decryptor, and the demuxer decrypts each frame, or each Enhanced AC-3 access unit, before it
parses it. A decrypted frame must keep its size. Packed MP3 has no SAMPLE-AES format and fails as unsupported.

In fragmented MP4 segments, `SAMPLE-AES` is Common Encryption `cbcs` and `SAMPLE-AES-CTR` is `cenc`. The segments
describe their own sample encryption (`tenc`, `senc` and the subsample map), so only the key comes from the playlist
and its IV is not used. The initialisation section is clear. The adaptive source decrypts each encrypted sample with
`umbra::drm::DecryptSample` and the segment's key before it queues it, so the samples leave the source clear.
`SAMPLE-AES-CTR` in MPEG-TS or packed audio fails as unsupported.

Low-latency HLS parts of all three formats are decrypted the same way. A part takes the key that was active when the
playlist listed it, so `EXT-X-KEY` may change between two parts of one segment, and a preload hint takes the key active
at the end of the playlist. Each chunk the fetcher delivers carries its part's key, and the adaptive source gives the
demuxer a new decryptor or cipher when a chunk's key differs from the one in use. An MPEG-TS PES keeps the
decryptor that was in use when its first packet arrived, so a PES without a length that the next PES completes, or one
that straddles a key change, still decrypts with the key it started under. The fetcher also keeps each queued
item's key reference, so a playlist refresh that renumbers the key table cannot change the key of a part already
queued. A complete segment fetched whole uses the key active at its `EXTINF`, which is also the key of
its last part.
