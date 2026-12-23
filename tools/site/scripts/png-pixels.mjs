import { inflateSync } from "node:zlib";

const signature = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
const channelsByColourType = new Map([[0, 1], [2, 3], [4, 2], [6, 4]]);

function paeth(left, up, upLeft) {
  const estimate = left + up - upLeft;
  const fromLeft = Math.abs(estimate - left);
  const fromUp = Math.abs(estimate - up);
  const fromUpLeft = Math.abs(estimate - upLeft);
  if (fromLeft <= fromUp && fromLeft <= fromUpLeft) {
    return left;
  }
  return fromUp <= fromUpLeft ? up : upLeft;
}

function unfilter(data, width, height, bytesPerPixel) {
  const stride = width * bytesPerPixel;
  const rows = Buffer.alloc(stride * height);
  for (let y = 0; y < height; y += 1) {
    const filter = data[y * (stride + 1)];
    const source = y * (stride + 1) + 1;
    const target = y * stride;
    for (let x = 0; x < stride; x += 1) {
      const left = x >= bytesPerPixel ? rows[target + x - bytesPerPixel] : 0;
      const up = y > 0 ? rows[target - stride + x] : 0;
      const upLeft = y > 0 && x >= bytesPerPixel ? rows[target - stride + x - bytesPerPixel] : 0;
      let predictor;
      switch (filter) {
        case 0:
          predictor = 0;
          break;
        case 1:
          predictor = left;
          break;
        case 2:
          predictor = up;
          break;
        case 3:
          predictor = (left + up) >> 1;
          break;
        case 4:
          predictor = paeth(left, up, upLeft);
          break;
        default:
          throw new Error(`Unsupported PNG filter ${filter}`);
      }
      rows[target + x] = (data[source + x] + predictor) & 0xff;
    }
  }
  return rows;
}

export function decodePng(buffer) {
  if (buffer.length < signature.length || !buffer.subarray(0, signature.length).equals(signature)) {
    throw new Error("Not a PNG image");
  }
  let header = null;
  const parts = [];
  for (let offset = signature.length; offset + 8 <= buffer.length;) {
    const length = buffer.readUInt32BE(offset);
    const type = buffer.toString("latin1", offset + 4, offset + 8);
    const body = buffer.subarray(offset + 8, offset + 8 + length);
    if (type === "IHDR") {
      header = { width: body.readUInt32BE(0), height: body.readUInt32BE(4), depth: body[8], colourType: body[9], interlace: body[12] };
    } else if (type === "IDAT") {
      parts.push(body);
    } else if (type === "IEND") {
      break;
    }
    offset += length + 12;
  }
  if (header === null || parts.length === 0) {
    throw new Error("Truncated PNG image");
  }
  const channels = channelsByColourType.get(header.colourType);
  if (header.depth !== 8 || header.interlace !== 0 || channels === undefined) {
    throw new Error("Only 8-bit non-interlaced greyscale, RGB and RGBA PNG images are supported");
  }
  const { width, height } = header;
  const rows = unfilter(inflateSync(Buffer.concat(parts)), width, height, channels);
  return {
    width,
    height,
    pixel(x, y) {
      if (!Number.isInteger(x) || !Number.isInteger(y) || x < 0 || y < 0 || x >= width || y >= height) {
        throw new RangeError(`Pixel ${x},${y} is outside ${width}x${height}`);
      }
      const at = (y * width + x) * channels;
      if (channels <= 2) {
        return [rows[at], rows[at], rows[at]];
      }
      return [rows[at], rows[at + 1], rows[at + 2]];
    },
  };
}
