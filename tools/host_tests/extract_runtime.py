#!/usr/bin/env python3
"""Extract the away-park runtime blocks from 03_宿主原文件/vehicle_logic.h.

The repo does not ship all firmware headers, so the host unit-test harness
compiles the extracted away-park blocks against small stubs instead.
"""
from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SKETCH = ROOT / "P4-CAN-Universal-v3.29.3"
SRC = SKETCH / "vehicle_logic.h"
WEB = SKETCH / "web_api.h"
OUT = Path(__file__).resolve().parent / "build" / "away_park_runtime_extract.inc"
WEB_OUT = Path(__file__).resolve().parent / "build" / "web_api_away_park_extract.inc"

START_STATE = "// ── 离车泊车 / away park"
END_STATE = "// Country/region settings overlay"
START_RUNTIME = "// ── 离车泊车 runtime"
END_RUNTIME = "static uint8_t countryOverrideModeSnapshot() {"
START_WEB = "static const char *awayParkPhaseName"
END_WEB = "static void httpSummonRangeUnlockUpdate() {"


def cut(text: str, start: str, end: str) -> str:
    i = text.find(start)
    if i < 0:
        raise SystemExit(f"start marker not found: {start!r}")
    j = text.find(end, i)
    if j < 0:
        raise SystemExit(f"end marker not found: {end!r}")
    return text[i:j]


def main() -> int:
    text = SRC.read_text(encoding="utf-8")
    state = cut(text, START_STATE, END_STATE)
    runtime = cut(text, START_RUNTIME, END_RUNTIME)
    web = cut(WEB.read_text(encoding="utf-8"), START_WEB, END_WEB)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(state + "\n" + runtime + "\n", encoding="utf-8")
    WEB_OUT.write_text(web, encoding="utf-8")
    print(f"extracted {len(state)} + {len(runtime)} chars -> {OUT}")
    print(f"extracted web {len(web)} chars -> {WEB_OUT}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
