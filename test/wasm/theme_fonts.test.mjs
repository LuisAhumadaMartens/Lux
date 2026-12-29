import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { pathToFileURL } from "node:url";

import { LuxPlayer } from "../../web/lux.mjs";
import { LuxUi } from "../../web/lux_ui.mjs";

const [modulePath, bundlePath] = process.argv.slice(2);
const { default: createModule } = await import(pathToFileURL(modulePath));
const player = LuxPlayer.create(await createModule());
const ui = LuxUi.create(player, { layout: "desktop", drawsThemeLayout: true, requestFrame: null });
try {
  const bundle = await readFile(bundlePath);
  const { files } = JSON.parse(bundle);
  const expected = {
    test: {
      family: "Noto Sans Hebrew",
      faces: [{ data: files["fonts/face.ttf"], style: "normal", weight: [400, 400] }],
    },
  };
  const fonts = () => {
    ui.takeFrame();
    return ui.section("theme_fonts").fonts;
  };
  assert.deepEqual(fonts(), expected);
  const report = player.registerTheme(bundle, { allowPublisherChange: true });
  assert.equal(report.registered, true, JSON.stringify(report));
  assert.equal(report.applied, true, JSON.stringify(report));
  assert.equal(report.id, "cat.example.font");
  assert.deepEqual(report.diagnostics.filter(({ rule }) => rule === "font_sanitiser_unavailable")
    .map(({ severity, file, member }) => [severity, file, member]), [["warning", "theme.json", "/fonts/test"]]);
  assert.deepEqual(fonts(), {});
  assert.deepEqual(ui.section("theme_tokens").tokens["typography.font_family.ui"].value, ["test", "inherit", "system"]);

  player.setSetting("ui.theme.signature", "required");
  assert.deepEqual(fonts(), expected);
} finally {
  ui.dispose();
  player.dispose();
}
