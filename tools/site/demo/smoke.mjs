import { resolve } from "node:path";
import { parseArgs } from "node:util";
import { fileURLToPath, pathToFileURL } from "node:url";
import { contextOptions, profiles } from "./profiles.mjs";

export const defaultPreset = "big-buck-bunny-webm";

function recordDiagnostic(entries, message) {
  if (entries.length < 8) {
    entries.push(message.slice(0, 500));
  }
}

function reportUrl(url) {
  const { origin, pathname, protocol } = new URL(url);
  return origin === "null" ? protocol : origin + pathname;
}

export async function runSmoke({
  url,
  playwright,
  profile = "desktop",
  preset = defaultPreset,
  timeoutMs = 90000,
  browserName = "chromium",
  requireEngine = false,
}) {
  const browser = await playwright[browserName].launch({ headless: true });
  const context = await browser.newContext(contextOptions(profile));
  const pageErrors = [];
  const requestErrors = [];
  try {
    const page = await context.newPage();
    page.on("pageerror", (error) => recordDiagnostic(pageErrors, error.message));
    page.on("requestfailed", (request) => {
      recordDiagnostic(requestErrors, `${request.failure().errorText} ${reportUrl(request.url())}`);
    });
    page.on("response", (response) => {
      if (response.status() >= 400) {
        recordDiagnostic(requestErrors, `HTTP ${response.status()} ${reportUrl(response.url())}`);
      }
    });
    const target = new URL(url);
    const response = await page.goto(target.href, { waitUntil: "load", timeout: timeoutMs });
    if (response?.status() >= 400) {
      throw new Error(`The demo document returned HTTP ${response.status()}`);
    }
    await page.waitForSelector("html[data-demo=ready]", { timeout: timeoutMs });
    if (pageErrors.length > 0) {
      throw new Error("The page raised errors");
    }
    const presets = await page.locator("#preset-list button[data-preset]").count();
    if (presets === 0) {
      throw new Error("The page lists no presets");
    }
    const engine = await page.locator("html").getAttribute("data-engine");
    if (engine !== "ready") {
      if (requireEngine) {
        throw new Error(`The playback engine is ${engine}, so the page cannot play a preset`);
      }
      return { profile, engine, presets, played: false };
    }
    await page.locator(`button[data-preset="${preset}"]`).click();
    await page.waitForFunction(
      () => document.getElementById("player").currentTime > 0,
      undefined,
      { timeout: timeoutMs },
    );
    return { profile, engine, presets, played: true };
  } catch (error) {
    const details = [
      ...pageErrors.map((message) => `Page error: ${message}`),
      ...requestErrors.map((message) => `Request error: ${message}`),
    ];
    if (details.length === 0) {
      throw error;
    }
    throw new Error([error.message.trimEnd(), ...details].join("\n"), { cause: error });
  } finally {
    await context.close();
    await browser.close();
  }
}

async function main() {
  const { values } = parseArgs({
    options: {
      url: { type: "string" },
      profile: { type: "string", multiple: true },
      preset: { type: "string", default: defaultPreset },
      timeout: { type: "string", default: "90000" },
      "require-engine": { type: "boolean", default: false },
    },
  });
  if (!values.url) {
    throw new Error("--url is required");
  }
  const playwright = process.env.LUX_PLAYWRIGHT_PATH
    ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
    : await import("playwright");
  const names = values.profile?.length ? values.profile : Object.keys(profiles);
  let failed = false;
  for (const profile of names) {
    try {
      const result = await runSmoke({
        url: values.url,
        playwright,
        profile,
        preset: values.preset,
        timeoutMs: Number(values.timeout),
        requireEngine: values["require-engine"],
      });
      console.log(JSON.stringify(result));
      if (!result.played) {
        console.log(`::warning::The ${profile} profile found the engine ${result.engine}, so no preset was played`);
      }
    } catch (error) {
      failed = true;
      const message = `The ${profile} profile failed: ${error.message}`;
      if (process.env.GITHUB_ACTIONS === "true") {
        const escaped = message.replaceAll("%", "%25").replaceAll("\r", "%0D").replaceAll("\n", "%0A");
        console.log(`::error::${escaped}`);
      } else {
        console.error(message);
      }
    }
  }
  if (failed) {
    process.exitCode = 1;
  }
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  await main();
}
