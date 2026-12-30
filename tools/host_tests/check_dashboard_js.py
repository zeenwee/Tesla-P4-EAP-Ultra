#!/usr/bin/env python3
"""Extract inline <script> from dashboard_source.html and syntax-check with node."""
from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
HTML = ROOT / "P4-CAN-Universal-v3.29.3" / "dashboard_source.html"
OUT = Path(__file__).resolve().parent / "build" / "dashboard_script.js"


def main() -> int:
    html = HTML.read_text(encoding="utf-8")
    scripts = re.findall(r"<script[^>]*>(.*?)</script>", html, re.S)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text("\n;\n".join(scripts), encoding="utf-8")
    rc = subprocess.call(["node", "--check", str(OUT)])
    print(f"dashboard scripts={len(scripts)} node_exit={rc}")
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
