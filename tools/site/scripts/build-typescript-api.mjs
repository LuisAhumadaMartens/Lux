import { mkdtemp, mkdir, readFile, rm, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import ts from "typescript";
import { Application } from "typedoc";
import { settingsPanelDescriptors } from "../../../web/generated/settings_panel.mjs";

const root = fileURLToPath(new URL("../../..", import.meta.url));
const sdk = "web/lux.d.ts";
const settings = "web/generated/settings.d.mts";

export function readSidecar(markdown) {
  const entries = new Map();
  const sections = markdown.split(/^## /m).slice(1);
  for (const section of sections) {
    const endOfHeading = section.indexOf("\n");
    const name = section.slice(0, endOfHeading).trim().replace(/^`(.*)`$/, "$1");
    const description = section.slice(endOfHeading + 1).trim();
    if (!name || !description || description.includes("*/")) {
      throw new Error(`Invalid TypeScript API documentation for ${name}`);
    }
    if (entries.has(name)) {
      throw new Error(`Duplicate TypeScript API documentation for ${name}`);
    }
    entries.set(name, description);
  }
  return entries;
}

function sharedDocumentation(abiDocs) {
  const entries = new Map();
  for (const [, name, summary] of abiDocs.matchAll(/^\\def LUX_EVENT_(\w+)\n([^\n]+)/gm)) {
    entries.set(`LuxPlayerEventMap.${name.toLowerCase()}`, summary);
  }
  for (const [, name, summary] of abiDocs.matchAll(/^\\fn \w+ (lux_\w+)\([^\n]*\n([^\n]+)/gm)) {
    entries.set(`LuxModule._${name}`, summary);
  }
  for (const { key, description } of settingsPanelDescriptors) {
    entries.set(`LuxSettingValues.${key}`, description);
  }
  return entries;
}

function isPublicDeclaration(node) {
  return !node.modifiers?.some(({ kind }) =>
    kind === ts.SyntaxKind.PrivateKeyword || kind === ts.SyntaxKind.ProtectedKeyword);
}

function memberName(node, ast) {
  return node.name && ts.isStringLiteral(node.name) ? node.name.text : node.name.getText(ast);
}

export function documentDeclarations(filename, source, entries, shared, used) {
  const ast = ts.createSourceFile(filename, source, ts.ScriptTarget.Latest, true);
  const additions = [];
  const missing = new Set();
  const add = (node, name, optional = false) => {
    const description = entries.get(name) ?? shared.get(name);
    if (!description) {
      if (!optional) {
        missing.add(name);
      }
      return;
    }
    if (entries.has(name)) {
      used.add(name);
    }
    const start = node.getStart(ast);
    const lineStart = source.lastIndexOf("\n", start - 1) + 1;
    const indent = source.slice(lineStart, start).match(/^\s*/)[0];
    const lines = description.replaceAll("*/", "*&#47;").split("\n");
    additions.push([start, ["/**", ...lines.map((line) => ` * ${line}`), " */", ""].join(`\n${indent}`)]);
  };

  const addNested = (node, path) => {
    ts.forEachChild(node, (child) => {
      if (ts.isTypeLiteralNode(child)) {
        for (const member of child.members) {
          if (member.name) {
            const name = `${path}.${memberName(member, ast)}`;
            add(member, name, true);
            addNested(member, name);
          }
        }
      } else if (ts.isParameter(child)) {
        addNested(child, `${path}.${child.name.getText(ast)}`);
      } else {
        addNested(child, path);
      }
    });
  };

  for (const statement of ast.statements) {
    if (!statement.modifiers?.some(({ kind }) => kind === ts.SyntaxKind.ExportKeyword)) {
      continue;
    }
    if (ts.isVariableStatement(statement)) {
      for (const declaration of statement.declarationList.declarations) {
        if (declaration.name.getText(ast) !== "settingKinds") {
          add(statement, declaration.name.getText(ast));
        }
      }
      continue;
    }
    const name = statement.name?.getText(ast);
    if (!name) {
      throw new Error(`Unnamed exported declaration in ${filename}`);
    }
    add(statement, name);
    if (!statement.members) {
      addNested(statement, name);
    }
    for (const member of statement.members ?? []) {
      if (isPublicDeclaration(member)) {
        const qualified = `${name}.${member.name ? memberName(member, ast) : "constructor"}`;
        add(member, qualified);
        addNested(member, qualified);
      }
    }
  }

  if (missing.size) {
    throw new Error(`Missing TypeScript API documentation in ${filename}:\n${[...missing].join("\n")}`);
  }
  for (const [start, comment] of additions.reverse()) {
    source = source.slice(0, start) + comment + source.slice(start);
  }
  return source;
}

export async function buildReference(output) {
  const [sidecar, abiDocs, sdkSource, settingSource] = await Promise.all([
    readFile(join(root, "docs/api/typescript/sdk.md"), "utf8"),
    readFile(join(root, "docs/api/cpp/lux/c_api.md"), "utf8"),
    readFile(join(root, sdk), "utf8"),
    readFile(join(root, settings), "utf8"),
  ]);
  const entries = readSidecar(sidecar);
  const shared = sharedDocumentation(abiDocs);
  const used = new Set();
  const sdkWithDocs = documentDeclarations(sdk, sdkSource, entries, shared, used);
  const settingsWithDocs = documentDeclarations(settings, settingSource, entries, shared, used);
  const stale = [...entries.keys()].filter((name) => !used.has(name));
  if (stale.length) {
    throw new Error(`Stale TypeScript API documentation:\n${stale.join("\n")}`);
  }

  const staging = await mkdtemp(join(tmpdir(), "lux-typescript-api-"));
  try {
    await mkdir(join(staging, "generated"));
    const tsconfig = join(staging, "tsconfig.json");
    const entryPoint = join(staging, "lux.d.ts");
    await Promise.all([
      writeFile(entryPoint, sdkWithDocs),
      writeFile(join(staging, "generated/settings.d.mts"), settingsWithDocs),
      writeFile(join(staging, "package.json"), JSON.stringify({ name: "@lux.cat/player", type: "module" })),
      writeFile(tsconfig, JSON.stringify({
        compilerOptions: { module: "NodeNext", target: "ES2022", strict: true, types: [] },
        files: ["lux.d.ts"],
      })),
    ]);
    const app = await Application.bootstrap({
      tsconfig,
      entryPoints: [entryPoint],
      name: "Lux TypeScript SDK",
      readme: "none",
      disableSources: true,
      excludePrivate: true,
      excludeProtected: true,
      validation: { notDocumented: true },
      treatWarningsAsErrors: true,
    });
    const project = await app.convert();
    if (project) {
      app.validate(project);
      if (!app.logger.hasErrors() && !app.logger.hasWarnings()) {
        await app.generateDocs(project, output);
      }
    }
    if (!project || app.logger.hasErrors() || app.logger.hasWarnings()) {
      throw new Error("TypeScript API reference generation failed");
    }
  } finally {
    await rm(staging, { recursive: true, force: true });
  }
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const [output] = process.argv.slice(2);
  if (!output) {
    throw new Error("Usage: pnpm run build:typescript-api <output directory>");
  }
  await buildReference(resolve(output));
}
