"""Stand-in for the Demucs step: splits a float32 WAV into 6 stems that add back up to it."""
import os, struct, sys
inp, out = sys.argv[1], sys.argv[2]
data = open(inp, "rb").read()
pos, fmt, raw = 12, None, None
while pos + 8 <= len(data):
    cid, size = data[pos:pos + 4], struct.unpack("<I", data[pos + 4:pos + 8])[0]
    if cid == b"fmt ": fmt = struct.unpack("<HHIIHH", data[pos + 8:pos + 24])
    if cid == b"data": raw = data[pos + 8:pos + 8 + size]
    pos += 8 + size + (size & 1)
tag, ch, rate, _, _, bits = fmt
assert tag in (3, 0xFFFE) and bits == 32, fmt
n = len(raw) // 4
vals = struct.unpack("<%df" % n, raw)
os.makedirs(out, exist_ok=True)
weights = {"vocals": .3, "drums": .25, "bass": .2, "guitar": .1, "piano": .1, "other": .05}
for name, w in weights.items():
    body = struct.pack("<%df" % n, *[v * w for v in vals])
    with open(os.path.join(out, name + ".wav"), "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(body)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 3, ch, rate, rate * ch * 4, ch * 4, 32))
        f.write(b"data" + struct.pack("<I", len(body)) + body)
print("STEMS " + ",".join(weights), flush=True)
