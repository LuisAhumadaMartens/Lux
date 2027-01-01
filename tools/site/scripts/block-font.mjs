const UNITS_PER_EM = 1000;
const ADVANCE = 500;
const ASCENT = 800;
const DESCENT = 199;
const RANGES = [[0x20, 0x24f], [0x2000, 0x206f], [0x2212, 0x2212]];

function words(...values) {
  const bytes = Buffer.alloc(values.length * 2);
  values.forEach((value, index) => bytes.writeUInt16BE(value & 0xffff, index * 2));
  return bytes;
}

function longs(...values) {
  const bytes = Buffer.alloc(values.length * 4);
  values.forEach((value, index) => bytes.writeUInt32BE(value >>> 0, index * 4));
  return bytes;
}

function notdefGlyph() {
  return Buffer.concat([
    words(1, 50, 0, 450, 700, 3, 0),
    Buffer.from([1, 1, 1, 1]),
    words(50, 0, 400, 0),
    words(0, 700, 0, -700),
  ]);
}

function characterMap() {
  const segments = [];
  let glyph = 1;
  for (const [start, end] of RANGES) {
    segments.push({ start, end, delta: glyph - start });
    glyph += end - start + 1;
  }
  segments.push({ start: 0xffff, end: 0xffff, delta: 1 });
  const searchRange = 2 * 2 ** Math.floor(Math.log2(segments.length));
  const length = 16 + segments.length * 8;
  const subtable = Buffer.concat([
    words(4, length, 0, segments.length * 2, searchRange, Math.log2(searchRange / 2), segments.length * 2 - searchRange),
    words(...segments.map((segment) => segment.end)),
    words(0),
    words(...segments.map((segment) => segment.start)),
    words(...segments.map((segment) => segment.delta)),
    words(...segments.map(() => 0)),
  ]);
  return { table: Buffer.concat([words(0, 1, 3, 1), longs(12), subtable]), glyphCount: glyph };
}

function names() {
  const entries = [[1, "LuxBlocks"], [2, "Regular"], [4, "LuxBlocks Regular"], [6, "LuxBlocks-Regular"]];
  const strings = entries.map(([, text]) => Buffer.from(text, "utf16le").swap16());
  let offset = 0;
  const records = entries.map(([id], index) => {
    const record = words(3, 1, 0x409, id, strings[index].length, offset);
    offset += strings[index].length;
    return record;
  });
  return Buffer.concat([words(0, entries.length, 6 + entries.length * 12), ...records, ...strings]);
}

function metrics() {
  return Buffer.concat([
    words(4, ADVANCE, 400, 5, 0),
    words(650, 600, 0, 75, 650, 600, 0, 350),
    words(50, 300, 0),
    Buffer.alloc(10),
    longs(1, 0, 0, 0),
    Buffer.from("LUX ", "ascii"),
    words(0xc0, 0x20, 0x2212, ASCENT, -DESCENT, 0, ASCENT, DESCENT),
    longs(1, 0),
    words(500, 700, 0, 0x20, 0),
  ]);
}

function checksum(table) {
  const padded = Buffer.concat([table, Buffer.alloc((4 - (table.length % 4)) % 4)]);
  let sum = 0;
  for (let offset = 0; offset < padded.length; offset += 4) {
    sum = (sum + padded.readUInt32BE(offset)) >>> 0;
  }
  return { padded, sum };
}

export function blockFont() {
  const glyph = notdefGlyph();
  const { table: cmap, glyphCount } = characterMap();
  const tables = [
    ["OS/2", metrics()],
    ["cmap", cmap],
    ["glyf", glyph],
    ["head", Buffer.concat([
      longs(0x00010000, 0x00010000, 0, 0x5f0f3cf5), words(3, UNITS_PER_EM), longs(0, 0, 0, 0),
      words(50, 0, 450, 700, 0, 8, 2, 0, 0),
    ])],
    ["hhea", Buffer.concat([
      longs(0x00010000), words(ASCENT, -DESCENT, 0, ADVANCE, 0, 0, 450, 1, 0, 0, 0, 0, 0, 0, 0, 1),
    ])],
    ["hmtx", Buffer.concat([words(ADVANCE, 50), Buffer.alloc((glyphCount - 1) * 2)])],
    ["loca", words(0, ...Array.from({ length: glyphCount }, () => glyph.length / 2))],
    ["maxp", Buffer.concat([longs(0x00010000), words(glyphCount, 4, 1, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0)])],
    ["name", names()],
    ["post", Buffer.concat([longs(0x00030000, 0), words(-100, 50), longs(1, 0, 0, 0, 0)])],
  ];
  const searchRange = 16 * 2 ** Math.floor(Math.log2(tables.length));
  const header = Buffer.concat([
    longs(0x00010000),
    words(tables.length, searchRange, Math.log2(searchRange / 16), tables.length * 16 - searchRange),
  ]);
  let offset = header.length + tables.length * 16;
  const records = [];
  const bodies = [];
  for (const [tag, table] of tables) {
    const { padded, sum } = checksum(table);
    records.push(Buffer.concat([Buffer.from(tag, "ascii"), longs(sum, offset, table.length)]));
    bodies.push(padded);
    offset += padded.length;
  }
  const font = Buffer.concat([header, ...records, ...bodies]);
  const headOffset = font.readUInt32BE(header.length + tables.findIndex(([tag]) => tag === "head") * 16 + 8);
  font.writeUInt32BE((0xb1b0afba - checksum(font).sum) >>> 0, headOffset + 8);
  return font;
}
