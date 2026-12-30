# Theme signatures

A theme bundle can carry a signature that says who published it
([ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md), "Signatures and
publishers"). Validation stays the safety boundary: a theme is bounded data whoever wrote it. The signature
answers one question, which is who published these bytes, and the player answers it without a network.

This page describes what `umbra::theme` does with a signature. The
[signing guide](../guides/signing-a-theme.md) is the page for a theme author.

## The two files

| File | Contents |
|------|----------|
| `<id>-<version>.lux` | The theme bundle. Its bytes are what is signed |
| `<id>-<version>.lux.sigstore.json` | A Sigstore bundle: the signing certificate, the signature, the transparency log entry and the evidence of the signing time |

The verifier reads Sigstore bundles of form 0.3, under either spelling of the media type
(`application/vnd.dev.sigstore.bundle.v0.3+json` and `application/vnd.dev.sigstore.bundle+json;version=0.3`),
that carry one certificate and a message signature. This is what `cosign sign-blob --bundle` writes by default,
and `cosign` 3.1.7 was the current release when the verifier was written. Any other form (an older or newer
bundle version, a DSSE envelope, a signature made with a bare public key) is not evaluated: the theme loads as
`unverified` with the reason `unsupported`.

The public Sigstore services were checked on 29 December 2026, from the signing configurations that Sigstore
publishes for its two instances:

| Instance | Transparency log | Evidence of the signing time |
|----------|------------------|------------------------------|
| Production | Rekor version 1: `hashedrekord` 0.0.1 entries, a signed entry timestamp and an inclusion proof, with an ECDSA P-256 log key | The signed entry timestamp, and an RFC 3161 timestamp from Sigstore's timestamp authority |
| Staging | Rekor version 2: `hashedrekord` 0.0.2 entries and an inclusion proof under an Ed25519 checkpoint, with no signed entry timestamp | The RFC 3161 timestamp alone |

Production's trusted root already lists a Rekor version 2 log, so the verifier reads both kinds of entry. A
Sigstore timestamp authority signs with an ECDSA P-384 key over a SHA-256 digest, which is why the port contract
has `SignatureAlgorithm::kEcdsaP384Sha256` ([cryptography](cryptography.md)).

## What a build trusts

A build with `LUX_THEME_SIGNATURES=ON` embeds one **trust snapshot**, the file that `LUX_THEME_TRUST_SNAPSHOT`
names. It is a JSON document of the media type `application/vnd.cat.lux.trust-snapshot.v1+json`:

| Member | Contents |
|--------|----------|
| `sequence` | A whole number that only grows from one snapshot to the next |
| `issuedAt` | When the snapshot was issued, as an RFC 3339 time in UTC |
| `officialIdentity` | The token `issuer`, the `workflow` path, the numeric `repositoryId` and `ownerId`, the `runnerEnvironment` and `themeRefs`, the references that may sign an official theme. A reference ending in `*` matches any longer reference with that beginning |
| `revocations` | The revocation list. It must be an empty list until revocations are applied (#1772): a snapshot that lists one is refused whole, so that a build never ignores a revocation it was given |
| `trustedRoot` | Sigstore's `trusted_root.json`, unchanged: the certificate authorities, the certificate logs, the transparency logs and the timestamp authorities, each with the period it is valid for |

The reader is strict. A member that is missing, a key without a start of validity, an authority without a
certificate or a snapshot over 1 MiB refuses the whole snapshot.

The snapshot in the repository, `umbra/theme/trust/test-snapshot.json`, is for tests. Its trusted root is the
one of Sigstore's **staging** instance, taken from commit `9f1c107e4ae6b38b86bc4f54c175df9a0493800d` of
`sigstore/root-signing-staging` (Apache-2.0), and its official identity is this repository's release workflow.
A released build must not ship it: the production snapshot, its updates and its persistence arrive with #1772,
and `LUX_THEME_SIGNATURES` stays `OFF` by default until then.

`LUX_THEME_SIGNATURES` needs `LUX_THEME_RUNTIME_LOADER`, because only a bundle registered at run time carries a
signature. A build without it does not link the verifier.

## Verification

`VerifyThemeSignature` in `umbra/theme/signature_verifier.h` takes the bundle bytes, the signature file, a trust
snapshot and the port's `CryptoProvider`. It reads no clock, no file and no network. The steps are those of the
ADR, and each names the reason it reports when it fails:

| Step | What must hold | Reason when it does not |
|------|----------------|-------------------------|
| Read | The file is a Sigstore bundle within the limits below, and its certificate can be read | `malformed` |
| 1 | The SHA-256 or SHA-384 digest of the bundle equals the signed digest, and the signature verifies under the certificate's key | `digest`, `signature` |
| 4 | Each log entry records this signature, this certificate and this digest. Its inclusion proof gives the root hash of the checkpoint (RFC 9162), and the log signed the checkpoint | `log_entry`, `inclusion_proof`, `checkpoint` |
| 2 | The signing time comes from a log's signed entry timestamp, which must verify, or from an RFC 3161 timestamp whose imprint is the hash of this signature and whose signer chains to a timestamp authority of the snapshot. At least one such time exists | `entry_timestamp`, `timestamp`, `signing_time` |
| 3 | The certificate is signed by an authority of the snapshot, is one for code signing, and carries a certificate timestamp that a certificate log of the snapshot signed over the precertificate. Every signing time lies within the certificate's life | `certificate`, `certificate_timestamp`, `signing_time` |
| 5 | Every log key, authority and certificate log key that was used was valid, by the snapshot, at every signing time | `validity` |
| 6 | The certificate names who signed: a repository owner or an email address | See below |

Step 4 runs before steps 2 and 3 because a log entry is one source of the signing time. When several times are
established the earliest is the signing time, and steps 3 and 5 must hold for all of them.

A timestamp is trusted only through the snapshot. A token may carry its signer's certificate, but that
certificate must itself be signed by a certificate the snapshot pins.

### The three outcomes

| Outcome | When | What the registry does |
|---------|------|------------------------|
| Verified | Every step holds | The theme is `verified`, or `lux_official` when the identity is the official one |
| Not evaluated | The evidence is sound as far as the player can tell, but something it needs is not in the snapshot (`issuer_unknown`) or is in a form it does not read (`unsupported`) | The theme loads as `unverified` with that reason, and the diagnostic `theme.signature.<reason>` is a warning |
| Broken | A step contradicts the bundle | Registration fails with `theme.signature.<reason>`. A broken signature is never treated as a missing one |

`issuer_unknown` covers a log, a certificate authority, a certificate log or a timestamp authority that the
snapshot does not list, as after a key rotation that the snapshot predates. A certificate whose issuer has the
name of a pinned authority and another key is in this group too, because that is what a rotated key looks like.
`unsupported` covers another bundle form, an RSA authority, an algorithm the platform's provider does not
verify, and a certificate that names neither an owner nor an email address. Removing the signature would give
the same `unverified` state in both groups, so neither hands a forger anything.

### Identities

| Certificate | Identity | Shown as |
|-------------|----------|----------|
| Issued to a workflow | The token issuer, a space and the numeric identifier of the repository's owner | The owner's address without its scheme, such as `github.com/<owner>` |
| Issued to a person | The token issuer, a space and the email address | The email address |

The identity is the string that `ui.theme.publishers` lists and that the registry compares. The official
identity is matched on numbers, never on names: the issuer, the owner and repository identifiers and the runner
environment equal those of the snapshot, the workflow that built and the workflow that signed are the same file
at the snapshot's path, and that file was taken at the signed reference, which matches one of `themeRefs`.

## What the registry does with the result

`ThemeRegistry::Register` verifies before it unpacks, so the bytes of a bundle whose signature is broken are
never parsed. It then applies these rules:

| Situation | Result |
|-----------|--------|
| No signature | `unverified`, with no reason |
| A lower version than the highest verified for the same `id` and identity | `theme.registry.version`, unless the request allows a downgrade. The highest version is remembered for the life of the registry, also after another publisher took the `id` |
| The `id` is held by a verified or official bundle, and the new bundle is unsigned, not evaluated or from another identity | `theme.registry.publisher`, unless the request allows a change of publisher |
| The `id` is held by an unverified bundle and the new one is verified | Replaced. Nobody's identity is displaced |
| The snapshot is older than `ui.theme.trust.max_age_days` whole days by the device's clock | `verified` and `lux_official` are reported as `unverified` with the reason `trust_stale`. The stored state is unchanged, so the rules above still protect the publisher |
| `ui.theme.signature` is `required` | Only `embedded`, `lux_official` and `verified` themes register and open. `ui.theme.publishers`, when not empty, narrows `verified` to the listed identities; `lux_official` is not narrowed |
| `ui.theme.signature` is `required` in a build that does not verify | `theme.signature.unavailable`, an error: no bundle can register, and the themes of the build still open |

The three policy settings apply live. When `ui.theme.signature`, `ui.theme.publishers` or
`ui.theme.trust.max_age_days` changes, a UI selects its theme again under the new policy. If the store refuses the
selection and the theme the UI draws is no longer admitted either, because its publisher left the list or the snapshot
became too old, the UI returns to the default theme of the build and the report names `theme.registry.signature`. A
theme that the new policy still admits stays. The age is compared when a setting changes, not while a theme is drawn.

Persisting the highest version across launches, the revocation list and snapshot updates belong to #1772.

`ThemeStore::Themes` lists every theme with its `Publisher`: the state, the identity, the name to show and the
reason. The C ABI does not carry the signature file or these fields yet.

## Limits

| Limit | Value |
|-------|-------|
| Signature file | 256 KiB |
| Log entries | 8 |
| Hashes in an inclusion proof | 64 |
| RFC 3161 timestamps | 8 |
| Certificate | 16 KiB |
| Trust snapshot | 1 MiB |

## `lux-theme verify`

`lux-theme verify` runs the same verifier ([tool reference](../../antumbra/apps/lux-theme/README.md#verify)).
It prints the state, the publisher, the identity and the signing time, and its status is 0 only for a verified
or official theme.

## Tests

- `umbra_theme_signature_tests` signs with a Sigstore of its own, made at run time from generated keys: a
  certificate authority, a certificate log, a Rekor version 1 log, a Rekor version 2 log and a timestamp
  authority. It covers each step, each altered byte and each registry rule.
- `theme_signature_fuzzer` gives arbitrary bytes to the bundle reader, the snapshot reader and every step.
- The verifier was also run against the bundles of the
  [sigstore-conformance](https://github.com/sigstore/sigstore-conformance) suite at commit
  `b65857fd4b701d20f1b0280a366a48de81df5ba5`, with its bundles of form 0.1 and 0.2 rewritten to form 0.3 so
  that they are evaluated. Of the 58 message-signature cases, 57 gave the expected result. The other one is
  signed under an RSA test authority, which the verifier reports as `unsupported`. The suite states no licence,
  so its files are not in the repository.
