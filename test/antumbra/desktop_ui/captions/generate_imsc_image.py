import base64
from pathlib import Path
import struct
import sys
import zlib

WIDTH = 160
HEIGHT = 48
BORDER = 6
STRIPES = [(220, 40, 40), (240, 190, 30), (40, 170, 70), (40, 110, 230), (170, 60, 200)]


def pixel(x, y):
    if x < BORDER or y < BORDER or x >= WIDTH - BORDER or y >= HEIGHT - BORDER:
        edge = min(x, y, WIDTH - 1 - x, HEIGHT - 1 - y)
        return (255, 255, 255, 0 if edge < 2 else 140)
    stripe = STRIPES[(x - BORDER) * len(STRIPES) // (WIDTH - 2 * BORDER)]
    alpha = 255 if (y - BORDER) < (HEIGHT - 2 * BORDER) // 2 else 128
    return (*stripe, alpha)


def chunk(kind, body):
    payload = kind + body
    return struct.pack(">I", len(body)) + payload + struct.pack(">I", zlib.crc32(payload))


def png():
    rows = b"".join(
        b"\x00" + bytes(channel for x in range(WIDTH) for channel in pixel(x, y))
        for y in range(HEIGHT)
    )
    header = struct.pack(">IIBBBBB", WIDTH, HEIGHT, 8, 6, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(rows, 9))
        + chunk(b"IEND", b"")
    )


def document():
    encoded = base64.b64encode(png()).decode("ascii")
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<tt xmlns="http://www.w3.org/ns/ttml" xmlns:tts="http://www.w3.org/ns/ttml#styling" xmlns:smpte="http://www.smpte-ra.org/schemas/2052-1/2010/smpte-tt" xml:lang="en" tts:extent="1280px 720px">
  <head>
    <metadata>
      <smpte:image xml:id="stripes" imageType="PNG" encoding="Base64">{encoded}</smpte:image>
    </metadata>
    <layout>
      <region xml:id="lower" tts:origin="25% 62%" tts:extent="50% 20%" />
    </layout>
  </head>
  <body>
    <div region="lower" begin="1s" end="3s" smpte:backgroundImage="#stripes" />
  </body>
</tt>
"""


if __name__ == "__main__":
    Path(sys.argv[1]).write_text(document(), encoding="utf-8")
