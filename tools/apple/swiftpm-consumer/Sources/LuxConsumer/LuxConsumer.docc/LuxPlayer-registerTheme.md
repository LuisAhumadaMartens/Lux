# ``LuxConsumer/LuxPlayer/registerTheme(_:digest:allowDowngrade:allowPublisherChange:)``

Registers the bytes of a `.lux` theme bundle with the player, beside the themes that the build embeds.

The returned report says in `registered` whether the player now holds the bundle and gives the reasons in
`diagnostics` when it does not. A refused bundle is not an error. Set `ui.theme.id` to select a registered theme.

Pass `digest`, 64 hexadecimal digits, to refuse a bundle with another SHA-256 digest. `allowDowngrade` lets the bundle
replace a registered theme of a higher version, and `allowPublisherChange` lets it replace a theme of the build under
the same identifier.

A build without the runtime theme loader, which includes the released framework, registers nothing and reports the
rule `theme.registry.unavailable`. The call throws ``LuxError/unsupported`` when the framework has no theme
registration at all.
