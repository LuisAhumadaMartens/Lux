const crcTable = Uint32Array.from({ length: 256 }, (_, index) => {
  let crc = index;
  for (let bit = 0; bit < 8; ++bit) {
    crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
  }
  return crc;
});

function crc32(bytes) {
  let crc = 0xffffffff;
  for (const byte of bytes) {
    crc = (crc >>> 8) ^ crcTable[(crc ^ byte) & 0xff];
  }
  return (crc ^ 0xffffffff) >>> 0;
}

function header(size, signature) {
  const view = new DataView(new ArrayBuffer(size));
  view.setUint32(0, signature, true);
  return view;
}

function fileFields(view, offset, nameLength, size, crc) {
  view.setUint16(offset, 20, true);
  view.setUint16(offset + 2, 0x0800, true);
  view.setUint16(offset + 8, 33, true);
  view.setUint32(offset + 10, crc, true);
  view.setUint32(offset + 14, size, true);
  view.setUint32(offset + 18, size, true);
  view.setUint16(offset + 22, nameLength, true);
}

export function zipFolder(name, files) {
  const encoder = new TextEncoder();
  const entries = [];
  const directory = [];
  let offset = 0;
  let directorySize = 0;
  for (const [path, bytes] of files) {
    const filename = encoder.encode(`${name}/${path}`);
    const crc = crc32(bytes);
    const local = header(30, 0x04034b50);
    fileFields(local, 4, filename.length, bytes.length, crc);
    entries.push(local.buffer, filename, bytes);

    const central = header(46, 0x02014b50);
    central.setUint16(4, 20, true);
    fileFields(central, 6, filename.length, bytes.length, crc);
    central.setUint32(42, offset, true);
    directory.push(central.buffer, filename);
    offset += local.byteLength + filename.length + bytes.length;
    directorySize += central.byteLength + filename.length;
  }
  const end = header(22, 0x06054b50);
  end.setUint16(8, files.size, true);
  end.setUint16(10, files.size, true);
  end.setUint32(12, directorySize, true);
  end.setUint32(16, offset, true);
  return new Blob([...entries, ...directory, end.buffer], { type: "application/zip" });
}
