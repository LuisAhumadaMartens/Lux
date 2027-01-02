import assert from "node:assert/strict";
import test from "node:test";

import { PLUGIN_PANEL_STYLE } from "./plugin_panel.mjs";

test("plug-in choice and result states use their theme tokens", () => {
  for (const role of [
    "choice-correct",
    "choice-wrong",
    "choice-disabled",
    "result",
  ]) {
    assert.ok(
      PLUGIN_PANEL_STYLE.includes(
        `var(--lux-player-menu-plugin-${role}-foreground)`,
      ),
      role,
    );
  }
});

test("plug-in actions use each player button state", () => {
  for (const state of ["", "-hover", "-pressed", "-focus", "-disabled"]) {
    assert.ok(
      PLUGIN_PANEL_STYLE.includes(`var(--lux-player-button-foreground${state})`),
      state,
    );
    assert.ok(
      PLUGIN_PANEL_STYLE.includes(`var(--lux-player-button-background${state})`),
      state,
    );
  }
});
