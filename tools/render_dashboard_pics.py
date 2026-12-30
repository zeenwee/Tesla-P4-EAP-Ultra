#!/usr/bin/env python3
"""Render the two product shots into the dashboard splash assets (900px JPEG)."""
from pathlib import Path
from PIL import Image

ROOT = Path(r"E:\tesla-fsd")
OUT = Path(__file__).resolve().parents[1] / "assets" / "dashboard"
OUT.mkdir(parents=True, exist_ok=True)

WIDTH = 800
QUALITY = 70

for src, dst in (("prompt_pics.png", "prompt_closed.jpg"),
                 ("prompt_pics_open.png", "prompt_open.jpg")):
    im = Image.open(ROOT / src).convert("RGB")
    im = im.resize((WIDTH, round(WIDTH * im.height / im.width)), Image.LANCZOS)
    p = OUT / dst
    im.save(p, "JPEG", quality=QUALITY, optimize=True, progressive=True)
    print(f"{p} {p.stat().st_size} bytes {im.size}")
