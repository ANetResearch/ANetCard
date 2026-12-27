#!/usr/bin/env python3
"""The strips of host/sprites.cc as PNG with a palette, index.json and one sheet to look at.   sprites_png.py <folder of the .pam> <folder for the PNG>"""
import json, re, sys
from pathlib import Path
from PIL import Image

src, out = Path(sys.argv[1]), Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
index = {}
tips = json.loads((src / "tips.json").read_text()) if (src / "tips.json").exists() else {}      # where the tip of the rod is, for each frame
for f in sorted(src.glob("*.pam")):
    name, w, h, n = re.fullmatch(r"(.+)_(\d+)x(\d+)_(\d+)", f.stem).groups()
    w, h, n = int(w), int(h), int(n)
    d = f.read_bytes()
    im = Image.frombytes("RGBA", (w * n, h), d[d.index(b"ENDHDR\n") + 7:])
    if name.startswith("water_"):                      # as rows of ten: no browser likes a picture 9,600 wide
        g = Image.new("RGBA", (w * 10, h * ((n + 9) // 10)))
        for i in range(n):
            g.paste(im.crop((i * w, 0, i * w + w, h)), (i % 10 * w, i // 10 * h))
        im = g.convert("RGB")
    im.save(out / f"{name}.png", optimize=True)
    index[name] = {"file": f"{name}.png", "w": w, "h": h, "frames": n, "columns": 10 if name.startswith("water_") else n, "fps": 15 if name.startswith("water_") else 8 if name.startswith("fish_") else 4}
for name, t in tips.items():
    if name in index and "fish" not in name:
        index[name]["rod_tip"] = t
(out / "index.json").write_text(json.dumps(index, indent=1) + "\n")
