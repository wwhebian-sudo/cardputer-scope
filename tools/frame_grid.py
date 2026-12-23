"""把四个模式的 RGB565 帧缓冲拼成 2x2 总览 PNG（仅用标准库）。"""
import struct
import zlib

W, H = 240, 135
N = W * H * 2
ORDER = ">"          # LGFX sprite 缓冲是大端 RGB565
SCALE = 2
FILES = ["f_scope.bin", "f_spec.bin", "f_freq.bin", "f_gen.bin"]

frames = []
for name in FILES:
    data = open(name, "rb").read()
    i = data.find(b"SCP1")
    if i < 0:
        print("missing header in", name)
        raise SystemExit(1)
    fr = data[i + 4: i + 4 + N]
    print(name, "header@", i, "bytes", len(fr))
    if len(fr) < N:
        print("incomplete", name)
        raise SystemExit(1)
    frames.append(fr)

OW, OH = W * 2 * SCALE, H * 2 * SCALE
rows = bytearray()
for by in range(2):
    for y in range(H):
        row = bytearray([0])
        for bx in range(2):
            fr = frames[by * 2 + bx]
            for x in range(W):
                v = struct.unpack_from(ORDER + "H", fr, (y * W + x) * 2)[0]
                r = (v >> 11) & 0x1F
                g = (v >> 5) & 0x3F
                b = v & 0x1F
                row += bytes((r * 255 // 31, g * 255 // 63, b * 255 // 31)) * SCALE
        for _ in range(SCALE):
            rows += row


def chunk(tag, payload):
    return (struct.pack(">I", len(payload)) + tag + payload
            + struct.pack(">I", zlib.crc32(tag + payload) & 0xffffffff))


png = b"\x89PNG\r\n\x1a\n"
png += chunk(b"IHDR", struct.pack(">IIBBBBB", OW, OH, 8, 2, 0, 0, 0))
png += chunk(b"IDAT", zlib.compress(bytes(rows), 9))
png += chunk(b"IEND", b"")
open("ui_all.png", "wb").write(png)
print("wrote ui_all.png", OW, "x", OH)
