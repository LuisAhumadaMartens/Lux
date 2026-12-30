import zlib, struct, sys, os
out = sys.argv[1]
def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
CH = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
def pack_row(samples, depth):
    if depth == 16:
        return b''.join(struct.pack('>H', s) for s in samples)
    if depth == 8:
        return bytes(samples)
    bits = ''.join(format(s, '0%db' % depth) for s in samples)
    bits += '0' * (-len(bits) % 8)
    return bytes(int(bits[i:i+8], 2) for i in range(0, len(bits), 8))
def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else (b if pb <= pc else c)
def filt(rows, bpp):
    res = b''
    prev = bytes(len(rows[0])) if rows else b''
    for i, row in enumerate(rows):
        f = i % 5
        o = bytearray()
        for j, v in enumerate(row):
            a = row[j - bpp] if j >= bpp else 0
            b = prev[j]
            c = prev[j - bpp] if j >= bpp else 0
            pred = [0, a, b, (a + b) // 2, paeth(a, b, c)][f]
            o.append((v - pred) & 255)
        res += bytes([f]) + bytes(o)
        prev = row
    return res
ADAM7 = [(0,0,8,8),(4,0,8,8),(0,4,4,8),(2,0,4,4),(0,2,2,4),(1,0,2,2),(0,1,1,2)]
def encode(name, w, h, ct, depth, pix, interlace=False, plte=None, trns=None, strategy=zlib.Z_DEFAULT_STRATEGY):
    ch = CH[ct]
    bpp = max(1, ch * depth // 8)
    if not interlace:
        rows = [pack_row([s for x in range(w) for s in pix[y][x]], depth) for y in range(h)]
        raw = filt(rows, bpp)
    else:
        raw = b''
        for (xs, ys, dx, dy) in ADAM7:
            pw = len(range(xs, w, dx)); ph = len(range(ys, h, dy))
            if pw == 0 or ph == 0: continue
            rows = [pack_row([s for x in range(xs, w, dx) for s in pix[y][x]], depth) for y in range(ys, h, dy)]
            raw += filt(rows, bpp)
    co = zlib.compressobj(9, zlib.DEFLATED, 15, 8, strategy)
    z = co.compress(raw) + co.flush()
    data = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, ct, 0, 0, 1 if interlace else 0))
    if plte: data += chunk(b'PLTE', bytes(v for e in plte for v in e))
    if trns is not None: data += chunk(b'tRNS', trns)
    half = len(z) // 2
    data += chunk(b'IDAT', z[:half]) + chunk(b'IDAT', z[half:]) + chunk(b'IEND', b'')
    open(os.path.join(out, name + '.png'), 'wb').write(data)
    exp = bytearray()
    for y in range(h):
        for x in range(w):
            s = pix[y][x]
            mx = (1 << depth) - 1
            sc = lambda v: v >> 8 if depth == 16 else (v if depth == 8 else v * 255 // mx)
            if ct == 0:
                a = 0 if trns is not None and s[0] == struct.unpack('>H', trns)[0] else 255
                exp += bytes([sc(s[0])] * 3 + [a])
            elif ct == 2:
                key = struct.unpack('>HHH', trns) if trns is not None else None
                a = 0 if key is not None and tuple(s) == key else 255
                exp += bytes([sc(s[0]), sc(s[1]), sc(s[2]), a])
            elif ct == 3:
                e = plte[s[0]]
                a = trns[s[0]] if trns is not None and s[0] < len(trns) else 255
                exp += bytes(e) + bytes([a])
            elif ct == 4:
                exp += bytes([sc(s[0])] * 3 + [sc(s[1])])
            else:
                exp += bytes(sc(v) for v in s)
    open(os.path.join(out, name + '.rgba'), 'wb').write(exp)
def grid(w, h, ch, depth, f):
    mx = (1 << depth) - 1
    return [[[f(x, y, c) % (mx + 1) for c in range(ch)] for x in range(w)] for y in range(h)]
encode('rgba8_dynamic', 32, 24, 6, 8, grid(32, 24, 4, 8, lambda x, y, c: [x * 8, y * 10, (x + y) * 4, 255 - ((x * y) & 63)][c]))
encode('rgba8_fixed', 32, 24, 6, 8, grid(32, 24, 4, 8, lambda x, y, c: [x * 8, y * 10, (x + y) * 4, 255 - ((x * y) & 63)][c]), strategy=zlib.Z_FIXED)
encode('rgb8_interlaced', 19, 13, 2, 8, grid(19, 13, 3, 8, lambda x, y, c: [x * 13, y * 19, x * y][c]), interlace=True)
encode('rgba16', 9, 7, 6, 16, grid(9, 7, 4, 16, lambda x, y, c: [x * 7000, y * 9000, (x + y) * 3000, 65535 - x * 500][c]))
encode('grey1', 13, 5, 0, 1, grid(13, 5, 1, 1, lambda x, y, c: (x + y) // 2))
encode('grey2_keyed', 11, 6, 0, 2, grid(11, 6, 1, 2, lambda x, y, c: x + y), trns=struct.pack('>H', 2))
encode('grey4_interlaced', 17, 11, 0, 4, grid(17, 11, 1, 4, lambda x, y, c: x * 3 + y), interlace=True)
encode('grey8_alpha', 10, 8, 4, 8, grid(10, 8, 2, 8, lambda x, y, c: [x * 25, 255 - y * 30][c]))
encode('rgb16_keyed', 6, 4, 2, 16, grid(6, 4, 3, 16, lambda x, y, c: [x * 10000, y * 12000, 777][c]), trns=struct.pack('>HHH', 10000, 12000, 777))
pal = [(0, 0, 0), (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0), (0, 255, 255), (255, 0, 255), (255, 255, 255), (128, 128, 128), (64, 32, 16)]
encode('palette4_transparent', 15, 9, 3, 4, grid(15, 9, 1, 4, lambda x, y, c: (x + 2 * y) % 10), plte=pal, trns=bytes([0, 128, 255, 64]))
encode('palette1', 16, 4, 3, 1, grid(16, 4, 1, 1, lambda x, y, c: (x ^ y) & 1), plte=[(10, 20, 30), (200, 210, 220)])
encode('one_pixel', 1, 1, 6, 8, [[[1, 2, 3, 4]]])
encode('palette8_interlaced', 20, 20, 3, 8, grid(20, 20, 1, 8, lambda x, y, c: (x * y) % 10), interlace=True, plte=pal)


def reference_rgba(name, w, h):
    data = open(os.path.join(out, name + '.png'), 'rb').read()
    position = 8
    compressed = b''
    while position < len(data):
        size = struct.unpack('>I', data[position:position + 4])[0]
        if data[position + 4:position + 8] == b'IDAT':
            compressed += data[position + 8:position + 8 + size]
        position += 12 + size
    raw = zlib.decompress(compressed)
    stride = w * 4
    result = bytearray()
    previous = bytearray(stride)
    for y in range(h):
        kind = raw[y * (stride + 1)]
        row = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for j in range(stride):
            a = row[j - 4] if j >= 4 else 0
            b = previous[j]
            c = previous[j - 4] if j >= 4 else 0
            row[j] = (row[j] + [0, a, b, (a + b) // 2, paeth(a, b, c)][kind]) & 255
        result += row
        previous = row
    open(os.path.join(out, name + '.rgba'), 'wb').write(result)


reference_rgba('w3c_altText1', 160, 120)
reference_rgba('w3c_aspectRatio3', 160, 120)
reference_rgba('w3c_aspectRatio4', 160, 90)
reference_rgba('w3c_aspectRatio6', 160, 120)
reference_rgba('w3c_image001', 640, 120)
