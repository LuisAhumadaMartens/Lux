import { createServer } from "node:http";
import { readFile } from "node:fs/promises";
import { extname, join, resolve, sep } from "node:path";
import { fileURLToPath } from "node:url";

const types = {
  ".html": "text/html; charset=utf-8", ".css": "text/css", ".js": "text/javascript", ".mjs": "text/javascript", ".json": "application/json",
  ".svg": "image/svg+xml", ".wasm": "application/wasm", ".webp": "image/webp", ".png": "image/png", ".woff2": "font/woff2",
  ".ttf": "font/ttf", ".vtt": "text/vtt",
};

async function fromFilmHost(url, headers) {
  for (let attempt = 1; ; attempt += 1) {
    try {
      const response = await fetch(url, { headers, signal: AbortSignal.timeout(20_000) });
      if (response.status < 500) return { response, body: Buffer.from(await response.arrayBuffer()) };
      throw new Error(`${url} answered ${response.status}`);
    } catch (error) {
      if (attempt === 3) throw error;
    }
  }
}

async function allowFilms(context) {
  await context.route("https://media.lux.cat/**", async (route) => {
    const range = route.request().headers().range;
    try {
      const { response, body } = await fromFilmHost(route.request().url(), range ? { range } : {});
      const headers = { "access-control-allow-origin": "*", "access-control-expose-headers": "*" };
      for (const name of ["content-type", "content-range", "accept-ranges"]) {
        if (response.headers.has(name)) headers[name] = response.headers.get(name);
      }
      await route.fulfill({ status: response.status, headers, body });
    } catch (error) {
      console.error(error.message);
      await route.abort().catch(() => {});
    }
  });
}

export async function openSite(site) {
  if (/^https?:/.test(site)) {
    return { origin: site, folder: fileURLToPath(new URL("../public/", import.meta.url)), allowFilms, close() {} };
  }
  const folder = resolve(site);
  const server = createServer(async (request, response) => {
    let path = resolve(join(folder, decodeURIComponent(new URL(request.url, "http://site").pathname)));
    if (path !== folder && !path.startsWith(folder + sep)) return response.writeHead(403).end();
    if (extname(path) === "") path = join(path, "index.html");
    try {
      const body = await readFile(path);
      response.writeHead(200, { "content-type": types[extname(path)] ?? "application/octet-stream" }).end(body);
    } catch {
      response.writeHead(404).end();
    }
  });
  await new Promise((ready, failed) => server.once("error", failed).listen(0, "127.0.0.1", ready));
  return {
    origin: `http://127.0.0.1:${server.address().port}/`, folder, allowFilms,
    close() {
      server.closeAllConnections();
      server.close();
    },
  };
}
