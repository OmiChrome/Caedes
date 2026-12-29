#!/usr/bin/env python3
"""shot.py PID SCALE BUFFER OUT.png: the panel's own pixels, read from the running program's shared buffer.
KWin's screenshot call crashes without a GPU, so this shows what was handed to KWin, not the whole
screen: the shadow and the dimming are missing. Test tool only; needs ImageMagick."""
import re, subprocess, sys
pid, scale, front, out = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
w = (770 * scale + 60) // 120
maps = re.findall(r"(\w+)-(\w+) \S+ \S+ \S+ (\d+) +/memfd:caedes", open(f"/proc/{pid}/maps").read())
maps.sort(key=lambda m: int(m[2]))  # the first buffer was made first
if front >= len(maps):
    sys.exit("shot.py: no panel buffer: is the panel open?")
a, b = int(maps[front][0], 16), int(maps[front][1], 16)
mem = open(f"/proc/{pid}/mem", "rb"); mem.seek(a); data = mem.read(b - a)
h = next(h for h in ((480 * scale + 60) // 120, (60 * scale + 60) // 120) if w * h * 4 <= len(data))
px = bytearray(data[:w * h * 4])  # premultiplied BGRA, laid over a plain backdrop
for i in range(0, len(px), 4):
    k = 255 - px[i + 3]
    if k:
        for c, back in enumerate((0x33, 0x2b, 0x2b)):
            px[i + c] = min(255, px[i + c] + back * k // 255)
        px[i + 3] = 255
subprocess.run(["magick", "-size", f"{w}x{h}", "-depth", "8", "bgra:-", "-alpha", "off", "-define",
                "png:exclude-chunks=date,time", out], input=bytes(px), check=True)
