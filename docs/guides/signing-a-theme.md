# Signing a theme

**Status:** this guide describes the design decided in
[ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md). Signing starts with
Lux 1.0. Until then no player verifies a signature, the `lux-theme` tool and the template repository do not
exist yet, and the commands below are the plan, not something to run today.

A signature tells a person **who published a theme**. It does not make a theme safe: every theme, signed or not,
is checked by the player's validator before it loads, and an unsigned theme that passes still loads. Sign your
theme so that people can tell your releases from copies and so that an old version cannot be passed off as your
latest.

## What people see

| Badge | When |
|-------|------|
| Lux official | The theme was signed by the release workflow of the Lux repository. Nobody else can get this badge |
| Verified, with your identity | Your signature checks out. For a theme signed in your GitHub repository the identity reads `github.com/<owner>` |
| Unverified | The theme has no signature, the player does not recognise the issuer or log, or the app considers the trust data stale |
| Built in | The theme is part of the app. The app vouches for it, and no signature is involved |

An app can choose to load signed themes only, or only themes from publishers it lists.

## How it works

Lux uses [Sigstore](https://www.sigstore.dev/) keyless signing. You never create or store a key.

1. Your GitHub workflow proves to Sigstore which repository and workflow it is.
2. Sigstore issues a certificate that is valid for ten minutes and names that repository, its owner and the
   workflow.
3. The workflow signs the theme bundle, and the signature is recorded in Rekor, a public log anyone can read.
4. The signature, the certificate and the log's proof go into one file that travels with your theme, so a
   player can check everything without a network connection.

## Sign in your repository

Start from the `lux-theme-template` repository, which carries this workflow. To release a version:

1. Set `version` in `theme.json`. Use [Semantic Versioning](https://semver.org/spec/v2.0.0.html), and never
   reuse a version for different content.
2. Push a tag for that version.
3. The workflow checks the theme, packs it, signs it and attaches two files to the release.

The signing job comes down to this:

```yaml
permissions:
  contents: write
  id-token: write

steps:
  - run: lux-theme check .
  - run: lux-theme pack . --output "$ID-$VERSION.lux"
  - run: cosign sign-blob --yes --bundle "$ID-$VERSION.lux.sigstore.json" "$ID-$VERSION.lux"
```

The check reports missing Lux icons as warnings. Community themes may use the default artwork for those icons.
Official themes run the strict check and supply every replaceable icon.

`id-token: write` is what lets the job prove its identity. Run it on GitHub-hosted runners, and pin the actions
that install `lux-theme` and `cosign` to a commit.

The two files belong together:

| File | Contents |
|------|----------|
| `<id>-<version>.lux` | Your theme as one bundle |
| `<id>-<version>.lux.sigstore.json` | The signature, the certificate and the log's proof |

Publish both, side by side. An app gives both to the player.

## What becomes public

The log entry is permanent and public. For a theme signed in a workflow it records the repository, its owner,
the workflow file, the tag and the digest of the bundle. It does not contain the theme.

## Signing on your own machine

`cosign sign-blob` also works from a terminal: it opens a browser and asks you to sign in.

Think before you do. The certificate then carries **the email address of the account you sign in with**, not
your GitHub name. That address is written to the public log and cannot be removed, and the badge shows the
address in place of `github.com/<owner>`. Signing in a workflow avoids both.

## Check a signature

`lux-theme verify` runs the same check as the player:

```sh
lux-theme verify cat.example.theme.dusk-1.2.0.lux
```

The stock Sigstore tool checks the same pair of files, if you tell it which identity to expect:

```sh
cosign verify-blob \
  --bundle cat.example.theme.dusk-1.2.0.lux.sigstore.json \
  --certificate-identity "https://github.com/<owner>/<repo>/.github/workflows/release.yml@refs/tags/v1.2.0" \
  --certificate-oidc-issuer "https://token.actions.githubusercontent.com" \
  cat.example.theme.dusk-1.2.0.lux
```

## Versions

- Each version is signed separately and has its own log entry, so your release history is public.
- A player remembers the highest version of your theme it has verified and refuses a lower one from you, unless
  the person using the app chooses to go back. This stops someone from serving an old release in place of your
  current one.
- A player ties a theme's `id` to its publisher. If the same `id` arrives from another publisher, the app has
  to confirm the change.

Your identity as a publisher is the numeric identifier GitHub gives your account or organisation, so renaming
the account keeps it. Moving the repository to another owner changes it. The name `github.com/<owner>` is only
what people are shown.

## When something goes wrong

| Problem | What happens | What to do |
|---------|--------------|------------|
| The bundle was changed after signing | The player refuses it and says why | Publish the two files exactly as the workflow made them |
| You released a version you regret | It keeps loading where it is installed | Release a higher version. To stop the old one from loading, open an issue in the Lux repository and ask for it to be added to the revocation list. Players refuse it, signed or not, once they have the list that names it |
| A signed theme shows `issuer_unknown` | The player does not recognise the issuer or log | The app can supply updated trust data |
| A signed theme shows `unsupported` | The signature is in a form this player does not read, or the build does not verify signatures | Sign with a current `cosign`, which writes the form the player reads |
| A signed theme shows `trust_stale` | The trust data is older than the app allows | The app can supply a signed snapshot chain even while the current snapshot is stale |
| The device is offline | Nothing changes | Verification needs no network |

Lux publishes the revocation list from its release workflow. An entry can name one bundle, one version or a
range of versions of a theme, or a publisher. A player that is offline keeps the list it has.

## Official themes

The themes in the Lux repository are signed only by its release workflow on a protected version tag, starting
with Lux 1.0. Before that they are trusted because they are built into the player, and a copy downloaded on its
own shows as unverified.

## Not yet post-quantum

Sigstore signs with elliptic-curve keys today. After Lux 1.0 the release workflow is to add a second,
post-quantum signature to official themes, and a community theme becomes post-quantum when Sigstore's own
service does, which is planned for 2027. A forged signature could only mislead about who published a theme,
because the validator, not the signature, decides what a theme may do.

## See also

- [ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md), under
  "Signatures and publishers"
- [Animating a theme](animating-a-theme.md)
- [Cosign: verifying signatures](https://docs.sigstore.dev/cosign/verifying/verify/)
