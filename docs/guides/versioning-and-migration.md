# Versioning, deprecation and migration

This guide says what you can rely on when you build against Lux, how the project versions its releases, how it retires
a name, a key or a code, and what to do when an upgrade changes something you use. It records the decisions in
[ADR-0012](../adr/0012-repository-topology-and-packaging.md),
[ADR-0017](../adr/0017-settings-schema-and-configuration.md),
[ADR-0023](../adr/0023-public-api-surface-and-media-error.md),
[ADR-0038](../adr/0038-sdk-bindings-through-a-public-c-abi.md) and
[ADR-0041](../adr/0041-releases-and-package-publication.md), and it says where those decisions are not yet enforced by
a tool.

## Where things stand

Nothing is published before 1.0.0. There is no registry package and no public release tag, so the only way to run Lux
today is to build it from a clone. Package and product names are provisional until the first public release and can
still change, so do not treat any coordinate in the documentation as reserved
([ADR-0041](../adr/0041-releases-and-package-publication.md)).

Before 1.0.0 the project may break any part of a public surface that is labelled `experimental`, in any commit, and
lists such a break in the notes of the next release. A part labelled `stable` is not expected to change. If one has to,
the release notes list it with every other breaking change. Pin the commit you build from and read the diff of the
public surface when you move it.

## One version for everything

Every package in the repository carries the same version, released from one tag
([ADR-0012](../adr/0012-repository-topology-and-packaging.md)). The npm package, the Maven artefacts, the Swift package,
the C++ archives and `lux-cli` for one release all report the same number, and you upgrade them together. A mixed set,
such as a web package from one release and a WebAssembly binary from another, is not supported.

After 1.0.0 the number follows [Semantic Versioning 2.0.0](https://semver.org/):

| Change | Number that moves |
|---|---|
| A fix that changes no public surface | patch |
| A new API, setting, event, error code or token, or a deprecation | minor |
| A removal, a rename without an alias, or a change of meaning | major |

A pre-release suffix such as `-rc.1` marks a candidate for the number that follows it and carries no compatibility
promise of its own.

## What each surface promises

| Surface | Before 1.0.0 | After 1.0.0 |
|---|---|---|
| Web, Kotlin and Swift SDK APIs | Each member is `stable` or `experimental` in the [conformance table](../reference/html-media-element-conformance.md); an `experimental` member may change in any release | SemVer |
| The public C ABI (`lux_` names, `LUX_C_API_VERSION`) | Experimental, documented and versioned | SemVer |
| The C++ API | Source-compatible only | Source-compatible only, so rebuild against the new headers |
| Settings keys | Each key is `stable` or `experimental` in the schema | A key is removed only in a major release |
| Error codes | A released code is never renumbered, reused or given a new meaning | The same |
| Design tokens | Each token is `stable` or `experimental`, with a deprecation path | SemVer |
| The Penumbra port contract | `penumbra::kApiVersion` bumps on every contract change | Same, and not a binary ABI |

A few rules sit behind the table.

- **The C ABI starts every extensible struct with `struct_size`**, so a struct can grow without a new entry point.
  Handles are opaque and generation-checked, and a released handle returns a defined error code
  ([ADR-0038](../adr/0038-sdk-bindings-through-a-public-c-abi.md)).
- **The C++ API is source-compatible only.** The installed headers are C++20 and the library has no stable binary
  interface, so rebuild your code when you upgrade. The same toolchain must build the engine and any Penumbra port you
  link with it.
- **A port is not a plug-in.** Core and ports rebuild together, and an out-of-tree installed port contract would need a
  separate packaging and ABI decision ([port contract](../architecture/port-contract.md)). Anyone writing a port follows
  the [porting guide](../architecture/porting-guide.md) and takes the `kApiVersion` of the release they target.
- **Error codes are permanent.** An application can switch on `LUX-1001` or on the four `MediaError` codes in any
  release. The [error catalogue](../reference/error-catalogue.md) never reuses a number, so a log from an older release
  keeps its meaning.

## How a name is retired

The policy is the same for a setting, a symbol, an event and a token:

1. **Rename or replace first, remove later.** A renamed setting keeps its former name as an alias. The schema records
   the alias with the release that added it and the release that removes it.
2. **Keep the old name for at least one minor release.** The alias is accepted, resolves to the new key and is marked
   deprecated in the [settings reference](../reference/settings/README.md), where a banner links to the replacement.
   The old key keeps its page anchor, so an old link still lands on the new entry. The C ABI and the SDKs keep a
   deprecated symbol for one minor release too.
3. **Remove it in the release the schema names.** Before 1.0.0 that is a later minor release. After 1.0.0 a setting,
   a symbol or a token is removed only in a major release, and only after a minor release has marked it deprecated.
4. **List it in the release notes.** Every deprecation and every removal appears there, with the replacement.

A change of meaning without a new name counts as a removal and waits for a major release after 1.0.0. Before 1.0.0 it is
listed as a breaking change.

The settings reference shows a `Deprecated` count for each namespace. At the time of writing it is zero everywhere, so
no setting is waiting for removal. The runtime warning that tells an application it used a deprecated key is still to
come; until it exists, read the release notes and the reference when you upgrade.

## Upgrading

Work through this list for each release you move across.

1. **Read the release notes** for the breaking changes and deprecations, starting with the oldest release you skipped.
2. **Check the surfaces you use** against the table above. If you only use `stable` members, the notes will name the few
   that changed. If you use `experimental` ones, read the notes more closely.
3. **Rebuild C++ code against the new headers** and fix source breaks. The compiler is the migration tool here, because
   the project treats a removed or changed signature as a breaking change and says so in the notes.
4. **Replace deprecated settings** that the reference marks. The replacement is on the banner of the old entry, and the
   alias works for at least one minor release.
5. **Re-check error handling** only if you switch on codes the notes say are new. Existing codes keep their number and
   meaning.
6. **Update every package together** and check that they report the same version.
7. **Check the port contract** if you maintain a port: compare `penumbra::kApiVersion` with the one your port was
   written for, and read what each version changed in the [port contract](../architecture/port-contract.md).

## What is still to come

- A first release. Until 1.0.0 is tagged, none of the rules above has been exercised against a published package, and
  the project has not yet used a deprecation alias for a real setting.
- The release workflow that builds, signs, attests and publishes from a tag
  ([#273](https://github.com/LuisAhumadaMartens/lux/issues/273)). It also fixes how breaking changes are labelled in the
  generated notes.
- The runtime deprecation warning for settings that are used through an alias.
- A CI gate that compares the public surface of a release candidate with the previous release and fails on a removal
  that the policy does not allow.
- The final package and product names
  ([#376](https://github.com/LuisAhumadaMartens/lux/issues/376)).
