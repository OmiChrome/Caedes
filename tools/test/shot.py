#!/usr/bin/env python3
"""shot.py PID SIZE BUFFER OUT.png: the panel's own pixels, read from the running program's shared buffer.
KWin's screenshot call crashes without a GPU, so this shows what was handed to KWin, not the whole
screen: the shadow and the dimming are missing. What shows through glass is plain, or the picture named by
BACKDROP. Test tool only; needs ImageMagick."""
import os, re, subprocess, sys
pid, front, out = sys.argv[1], int(sys.argv[3]), sys.argv[4]
w, h = map(int, sys.argv[2].split("x"))
maps = re.findall(r"(\w+)-(\w+) \S+ \S+ \S+ (\d+) +/memfd:caedes", open(f"/proc/{pid}/maps").read())
maps.sort(key=lambda m: int(m[2]))  # the first buffer was made first
if front >= len(maps):
    sys.exit("shot.py: no panel buffer: is the panel open?")
a, b = int(maps[front][0], 16), int(maps[front][1], 16)
mem = open(f"/proc/{pid}/mem", "rb"); mem.seek(a); data = mem.read(b - a)
px = bytearray(data[:w * h * 4])  # premultiplied BGRA
behind = b"\x33\x2b\x2b\xff" * (w * h)
if os.environ.get("BACKDROP"):
    behind = subprocess.run(["magick", os.environ["BACKDROP"], "-resize", f"{w}x{h}!", "-depth", "8", "bgra:-"], capture_output=True, check=True).stdout
for i in range(0, len(px), 4):
    k = 255 - px[i + 3]
    if k:
        for c in range(3):
            px[i + c] = min(255, px[i + c] + behind[i + c] * k // 255)
        px[i + 3] = 255
subprocess.run(["magick", "-size", f"{w}x{h}", "-depth", "8", "bgra:-", "-alpha", "off", "-define",
                "png:exclude-chunks=date,time", out], input=bytes(px), check=True)
