"""把 CardputerScope 串口回传的 RGB565 帧缓冲还原成 PNG（仅用标准库）。

用法: python frame_to_png.py capture.bin out.png [字节序]
字节序: '<' 小端(默认) 或 '>' 大端
"""
import struct
import zlib
import sys

W, H = 240, 135
N = W * H * 2
SCALE = 2

src = sys.argv[1] if len(sys.argv) > 1 else "capture.bin"
dst = sys.argv[2] if len(sys.argv) > 2 else "frame.png"
order = sys.argv[3] if len(sys.argv) > 3 else "<"

data = open(src, "rb").read()
i = data.find(b"SCP1")
if i < 0:
    print("no SCP1 header found, bytes =", len(data))
    sys.exit(1)
frame = data[i + 4: i + 4 + N]
print("header offset =", i, "frame bytes =", len(frame), "order =", order)
if len(frame) < N:
    print("incomplete frame")
    sys.exit(1)

OW, OH = W * SCALE, H * SCALE
rows = bytearray()
for y in range(H):
    row = bytearray([0])  # PNG filter type 0
    for x in range(W):
        v = struct.unpack_from(order + "H", frame, (y * W + x) * 2)[0]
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
open(dst, "wb").write(png)
print("wrote", dst, OW, "x", OH)
