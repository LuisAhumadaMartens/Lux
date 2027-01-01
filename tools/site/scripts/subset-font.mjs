export const latinRanges = Object.freeze([
  [0x0000, 0x024f], [0x02c6, 0x02dd], [0x0300, 0x036f], [0x2000, 0x206f],
  [0x2070, 0x209f], [0x20a0, 0x20cf], [0x2100, 0x214f], [0x2150, 0x218f],
  [0x2190, 0x21ff], [0x2200, 0x22ff], [0x25a0, 0x25ff], [0x2c60, 0x2c7f],
  [0xa720, 0xa7ff], [0xfb00, 0xfb06], [0xfeff, 0xfeff], [0xfffd, 0xfffd],
].map(Object.freeze));

export function unicodeRange(ranges) {
  const hex = (value) => value.toString(16).toUpperCase().padStart(4, "0");
  return ranges.map(([first, last]) => first === last ? `U+${hex(first)}` : `U+${hex(first)}-${hex(last)}`).join(", ");
}

function readFormat4(data, mappings) {
  const size = data.readUInt16BE(6);
  for (let end = 14; end < 14 + size; end += 2) {
    const start = end + size + 2;
    const delta = data.readUInt16BE(start + size);
    const index = start + size * 2;
    const offset = data.readUInt16BE(index);
    const first = data.readUInt16BE(start);
    const last = data.readUInt16BE(end);
    for (let code = first; code <= last; code++) {
      const id = offset ? data.readUInt16BE(index + offset + 2 * (code - first)) : code;
      if (offset && !id) continue;
      const glyph = (id + delta) & 0xffff;
      if (glyph) mappings.set(code, glyph);
    }
  }
}

function readCmap(cmap) {
  const mappings = new Map();
  const seen = new Set();
  let full = false;
  for (let i = 0; i < cmap.readUInt16BE(2); i++) {
    const offset = cmap.readUInt32BE(8 + 8 * i);
    if (seen.has(offset)) continue;
    seen.add(offset);
    const data = cmap.subarray(offset);
    const format = data.readUInt16BE(0);
    if (format === 4) readFormat4(data, mappings);
    if (format !== 12) continue;
    full = true;
    for (let group = 0; group < data.readUInt32BE(12); group++) {
      const at = 16 + 12 * group;
      const first = data.readUInt32BE(at);
      const last = data.readUInt32BE(at + 4);
      let glyph = data.readUInt32BE(at + 8);
      for (let code = first; code <= last; code++, glyph++) {
        if (glyph) mappings.set(code, glyph);
      }
    }
  }
  return { mappings, full };
}

function format4(groups) {
  const segments = groups.filter(({ first }) => first < 0xffff);
  segments.push({ first: 0xffff, last: 0xffff, glyph: 0 });
  const size = segments.length * 2;
  const selector = Math.floor(Math.log2(segments.length));
  const search = 2 << selector;
  const data = Buffer.alloc(16 + 4 * size);
  [4, data.length, 0, size, search, selector, size - search].forEach((value, i) => data.writeUInt16BE(value, 2 * i));
  segments.forEach(({ first, last, glyph }, i) => {
    data.writeUInt16BE(first === 0xffff ? last : Math.min(last, 0xfffe), 14 + 2 * i);
    data.writeUInt16BE(first, 16 + size + 2 * i);
    data.writeUInt16BE((glyph - first) & 0xffff, 16 + size * 2 + 2 * i);
  });
  return data;
}

function format12(groups) {
  const data = Buffer.alloc(16 + 12 * groups.length);
  data.writeUInt16BE(12, 0);
  data.writeUInt32BE(data.length, 4);
  data.writeUInt32BE(groups.length, 12);
  groups.forEach(({ first, last, glyph }, i) => {
    data.writeUInt32BE(first, 16 + 12 * i);
    data.writeUInt32BE(last, 20 + 12 * i);
    data.writeUInt32BE(glyph, 24 + 12 * i);
  });
  return data;
}

function writeCmap(entries, full) {
  const groups = [];
  for (const [code, glyph] of entries.sort(([a], [b]) => a - b)) {
    const group = groups.at(-1);
    if (group && code === group.last + 1 && glyph === group.glyph + code - group.first) {
      group.last = code;
    } else {
      groups.push({ first: code, last: code, glyph });
    }
  }
  const bmp = format4(groups);
  const header = Buffer.alloc(full ? 36 : 20);
  const next = header.length + bmp.length;
  const records = full ? [[0, 3, header.length], [0, 4, next], [3, 1, header.length], [3, 10, next]]
    : [[0, 3, header.length], [3, 1, header.length]];
  header.writeUInt16BE(records.length, 2);
  records.forEach(([platform, encoding, offset], i) => {
    header.writeUInt16BE(platform, 4 + 8 * i);
    header.writeUInt16BE(encoding, 6 + 8 * i);
    header.writeUInt32BE(offset, 8 + 8 * i);
  });
  return Buffer.concat([header, bmp, full ? format12(groups) : Buffer.alloc(0)]);
}

function splitGlyphs(data, offsets, long, count) {
  const offset = (i) => long ? offsets.readUInt32BE(4 * i) : offsets.readUInt16BE(2 * i) * 2;
  return Array.from({ length: count }, (_, i) => data.subarray(offset(i), offset(i + 1)));
}

function compact(glyphs, offsets, long, keep) {
  const parts = [];
  let length = 0;
  for (let i = 0; i <= glyphs.length; i++) {
    if (long) offsets.writeUInt32BE(length, 4 * i);
    else offsets.writeUInt16BE(length / 2, 2 * i);
    if (keep.has(i)) {
      parts.push(glyphs[i]);
      length += glyphs[i].length;
    }
  }
  return Buffer.concat(parts);
}

function compactVariations(gvar, count, keep) {
  const start = gvar.readUInt32BE(16);
  const wide = gvar.readUInt16BE(14) & 1;
  const offsets = gvar.subarray(20);
  const variations = splitGlyphs(gvar.subarray(start), offsets, wide, count);
  const data = compact(variations, offsets, wide, keep);
  const tuples = gvar.readUInt32BE(8);
  const length = 2 * gvar.readUInt16BE(4) * gvar.readUInt16BE(6);
  const prefix = gvar.subarray(0, start);
  if (!length || tuples < start) return Buffer.concat([prefix, data]);
  prefix.writeUInt32BE(start + data.length, 8);
  return Buffer.concat([prefix, data, gvar.subarray(tuples, tuples + length)]);
}

function keepComponents(glyphs, keep) {
  for (const id of keep) {
    const glyph = glyphs[id];
    if (!glyph.length || glyph.readInt16BE(0) >= 0) continue;
    let at = 10;
    let flags;
    do {
      flags = glyph.readUInt16BE(at);
      keep.add(glyph.readUInt16BE(at + 2));
      at += 4 + (flags & 1 ? 4 : 2);
      if (flags & 8) at += 2;
      if (flags & 64) at += 4;
      if (flags & 128) at += 8;
    } while (flags & 32);
  }
}

function checksum(data) {
  let sum = 0;
  for (let i = 0; i < data.length; i += 4) sum = (sum + data.readUInt32BE(i)) >>> 0;
  return sum;
}

function writeFont(header, tables) {
  tables.head.writeUInt32BE(0, 8);
  const parts = [header];
  let offset = header.length;
  let entry = 12;
  let head;
  for (const [tag, data] of Object.entries(tables)) {
    const padded = Buffer.alloc(Math.ceil(data.length / 4) * 4);
    data.copy(padded);
    if (tag === "head") head = offset;
    header.writeUInt32BE(checksum(padded), entry + 4);
    header.writeUInt32BE(offset, entry + 8);
    header.writeUInt32BE(data.length, entry + 12);
    parts.push(padded);
    offset += padded.length;
    entry += 16;
  }
  const output = Buffer.concat(parts);
  output.writeUInt32BE((0xb1b0afba - checksum(output)) >>> 0, head + 8);
  return output;
}

export function subsetFont(font, ranges) {
  const header = Buffer.from(font.subarray(0, 12 + 16 * font.readUInt16BE(4)));
  const tables = {};
  for (let entry = 12; entry < header.length; entry += 16) {
    const tag = header.toString("latin1", entry, entry + 4);
    const offset = header.readUInt32BE(entry + 8);
    tables[tag] = Buffer.from(font.subarray(offset, offset + header.readUInt32BE(entry + 12)));
  }
  const { head, maxp, glyf, loca, gvar } = tables;
  const count = maxp.readUInt16BE(4);
  const long = head.readUInt16BE(50);
  const glyphs = splitGlyphs(glyf, loca, long, count);
  const { mappings, full } = readCmap(tables.cmap);
  const entries = [...mappings].filter(([code]) => ranges.some(([first, last]) => first <= code && code <= last));
  const keep = new Set(glyphs.keys());
  for (const id of mappings.values()) keep.delete(id);
  keep.add(0);
  for (const [, id] of entries) keep.add(id);
  keepComponents(glyphs, keep);
  tables.cmap = writeCmap(entries, full);
  tables.glyf = compact(glyphs, loca, long, keep);
  if (gvar) tables.gvar = compactVariations(gvar, count, keep);
  return writeFont(header, tables);
}
