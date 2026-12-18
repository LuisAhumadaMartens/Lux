import { readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";

const breakFields = {
  stitched: { required: ["start", "duration"], optional: [] },
  "stitched-live": { required: ["start", "duration"], optional: [] },
  "server-guided": { required: ["content_start", "duration"], optional: ["resume_offset"] },
  "client-side": { required: ["content_start"], optional: [] }
};

function parseRecord(value, line) {
  const words = value.split(/[ \t]+/).filter((word) => word.length > 0);
  if (words.length === 0) {
    throw new Error(`line ${line}: a break needs an id`);
  }
  const fields = new Map();
  for (const word of words.slice(1)) {
    const equals = word.indexOf("=");
    const text = equals < 0 ? "" : word.slice(equals + 1);
    const number = Number(text);
    if (equals < 0 || text.trim() === "" || !Number.isFinite(number)) {
      throw new Error(`line ${line}: '${word}' is not a field=number pair`);
    }
    const name = word.slice(0, equals);
    if (fields.has(name)) {
      throw new Error(`line ${line}: '${name}' appears twice`);
    }
    fields.set(name, number);
  }
  return { id: words[0], fields };
}

function takeFields(record, required, optional, line) {
  const taken = {};
  for (const name of required) {
    if (!record.fields.has(name)) {
      throw new Error(`line ${line}: missing ${name}`);
    }
    taken[name] = record.fields.get(name);
    record.fields.delete(name);
  }
  for (const name of optional) {
    if (record.fields.has(name)) {
      taken[name] = record.fields.get(name);
      record.fields.delete(name);
    }
  }
  if (record.fields.size > 0) {
    throw new Error(`line ${line}: unknown field '${[...record.fields.keys()].sort()[0]}'`);
  }
  return taken;
}

export function parseAdTimelineFixture(text) {
  const fixture = {
    name: "",
    provenance: "",
    model: undefined,
    breaks: [],
    expectedBreaks: [],
    expectedSeeks: []
  };
  text.split("\n").forEach((raw, index) => {
    const line = index + 1;
    const trimmed = raw.trim();
    if (trimmed === "") {
      return;
    }
    const colon = trimmed.indexOf(":");
    if (colon < 0) {
      throw new Error(`line ${line}: expected 'key: value'`);
    }
    const key = trimmed.slice(0, colon).trim();
    const value = trimmed.slice(colon + 1).trim();
    if (key === "scenario") {
      fixture.name = value;
    } else if (key === "provenance") {
      fixture.provenance = value;
    } else if (key === "model") {
      if (fixture.model !== undefined) {
        throw new Error(`line ${line}: the model is already set`);
      }
      if (!(value in breakFields)) {
        throw new Error(`line ${line}: unknown model '${value}'`);
      }
      fixture.model = value;
    } else if (key === "break") {
      if (fixture.model === undefined) {
        throw new Error(`line ${line}: a break needs the model first`);
      }
      const record = parseRecord(value, line);
      const { required, optional } = breakFields[fixture.model];
      fixture.breaks.push({ id: record.id, ...takeFields(record, required, optional, line) });
    } else if (key === "expect_break") {
      const record = parseRecord(value, line);
      const fields = takeFields(record, ["start", "end", "content_start", "content_resume"], [], line);
      fixture.expectedBreaks.push({
        id: record.id,
        start: fields.start,
        end: fields.end,
        contentStart: fields.content_start,
        contentResume: fields.content_resume
      });
    } else if (key === "expect_seek") {
      const fields = takeFields(parseRecord(`seek ${value}`, line), ["to", "current", "content"], [], line);
      fixture.expectedSeeks.push({ to: fields.to, currentTime: fields.current, contentTime: fields.content });
    } else {
      throw new Error(`line ${line}: unknown key '${key}'`);
    }
  });
  if (fixture.name === "" || fixture.provenance === "" || fixture.model === undefined ||
      fixture.breaks.length === 0 || fixture.expectedBreaks.length === 0) {
    throw new Error("a fixture needs scenario, provenance, model, at least one break and at least one expect_break");
  }
  return fixture;
}

export function loadAdTimelineFixtures(directory) {
  return readdirSync(directory)
    .filter((name) => name.endsWith(".timeline"))
    .sort()
    .map((name) => ({ file: name, ...parseAdTimelineFixture(readFileSync(join(directory, name), "utf8")) }));
}
