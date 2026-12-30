#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Fetch GitHub traffic (views) + stargazers and render the README stats charts.

Usage:
    python tools/update_stats.py            # fetch -> merge docs/stats/history.json -> render SVGs
    python tools/update_stats.py --offline  # re-render the SVGs from the local history.json only

Token: env STATS_TOKEN / GH_TOKEN / GITHUB_TOKEN.
      /traffic/views needs push access (classic PAT with `repo`, or fine-grained PAT with
      Administration: read); the Actions GITHUB_TOKEN gets 403 there. Stargazers are public.

Outputs (relative to the repo root, UTF-8 / LF):
    docs/stats/history.json
    docs/images/stats-zh.svg
    docs/images/stats-en.svg

Stdlib only, so it runs on a bare ubuntu-latest runner (python3) as well as on Windows.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import sys
import urllib.error
import urllib.request
from datetime import date, datetime, timedelta, timezone
from pathlib import Path
from xml.sax.saxutils import escape

ROOT = Path(__file__).resolve().parent.parent
HISTORY = ROOT / "docs" / "stats" / "history.json"
IMAGES = ROOT / "docs" / "images"
DEFAULT_REPO = "zeenwee/waveshare-P4-EAP-Ultra"
API = "https://api.github.com"
UA = "p4can-stats-chart/1.0 (+https://github.com/zeenwee/waveshare-P4-EAP-Ultra)"

# ---- White Apple-style palette (identical to the README slides) ----
FONT = (
    "-apple-system,'SF Pro Text','SF Pro Display','Segoe UI',"
    "'Microsoft YaHei UI','PingFang SC','Hiragino Sans GB',sans-serif"
)
C_OUTLINE = "#e5e5ea"
C_CARD = "#f5f5f7"
C_TEXT = "#1d1d1f"
C_SUB = "#6e6e73"
C_MUTED = "#86868b"
C_GRID = "#e5e5ea"
C_BLUE = "#0071e3"
C_GREEN = "#34c759"

W, H = 880, 400
WINDOW_DAYS = 14

STR = {
    "zh": {
        "page_title": "仓库数据",
        "updated": "更新于 {date} · 每日自动更新",
        "views_title": "访问量 · 近 14 天",
        "views_sub": "次浏览 · 日均 {avg} 次 · 峰值 {peak} 次",
        "legend_views": "浏览",
        "legend_uniques": "访客",
        "views_note": "累计记录 {total} 次浏览（自 {since}）· 数据来源 GitHub Traffic API",
        "stars_title": "Star 数 · 累计",
        "stars_sub": "个 Star · 自 {since}",
        "stars_note": "数据来源 GitHub Stargazers API（按每个 Star 的时间累计）",
        "aria": "仓库数据：近 14 天访问量趋势与 Star 累计趋势",
    },
    "en": {
        "page_title": "Repository stats",
        "updated": "Updated {date} · refreshed daily",
        "views_title": "Views · last 14 days",
        "views_sub": "views · avg {avg}/day · peak {peak}",
        "legend_views": "Views",
        "legend_uniques": "Unique",
        "views_note": "{total} views recorded since {since} · source: GitHub Traffic API",
        "stars_title": "Stars · cumulative",
        "stars_sub": "stars · since {since}",
        "stars_note": "source: GitHub Stargazers API (cumulative by each star's timestamp)",
        "aria": "Repository stats: 14-day view trend and cumulative star trend",
    },
}


# --------------------------------------------------------------------------- #
# GitHub API
# --------------------------------------------------------------------------- #
def api_get(url: str, token: str, accept: str = "application/vnd.github+json"):
    req = urllib.request.Request(
        url,
        headers={
            "Authorization": f"Bearer {token}",
            "Accept": accept,
            "X-GitHub-Api-Version": "2022-11-28",
            "User-Agent": UA,
        },
    )
    try:
        with urllib.request.urlopen(req, timeout=30) as resp:
            body = resp.read().decode("utf-8")
            return json.loads(body), dict(resp.headers)
    except urllib.error.HTTPError as exc:
        detail = ""
        try:
            detail = exc.read().decode("utf-8", "replace")[:300]
        except Exception:
            pass
        hint = ""
        if exc.code == 403:
            hint = (
                " (token cannot read this endpoint: /traffic needs push access — use a PAT "
                "with `repo` scope or fine-grained Administration:read, not GITHUB_TOKEN)"
            )
        raise SystemExit(f"GitHub API {exc.code} for {url}{hint}: {detail}") from None
    except urllib.error.URLError as exc:
        raise SystemExit(f"Network error for {url}: {exc.reason}") from None


def fetch_views(repo: str, token: str):
    data, _ = api_get(f"{API}/repos/{repo}/traffic/views?per=day", token)
    out = {}
    for row in data.get("views", []):
        day = str(row.get("timestamp", ""))[:10]
        if len(day) == 10:
            out[day] = {
                "count": int(row.get("count", 0)),
                "uniques": int(row.get("uniques", 0)),
            }
    return out


def fetch_stargazers(repo: str, token: str):
    days = {}
    total = 0
    page = 1
    while page <= 60:  # safety cap: 6000 stars
        url = f"{API}/repos/{repo}/stargazers?per_page=100&page={page}"
        items, headers = api_get(url, token, accept="application/vnd.github.star+json")
        if not isinstance(items, list) or not items:
            break
        for it in items:
            ts = str(it.get("starred_at") or "")
            if len(ts) >= 10:
                days[ts[:10]] = days.get(ts[:10], 0) + 1
                total += 1
        if len(items) < 100:
            break
        next_link = str(headers.get("Link", "") or headers.get("link", ""))
        if 'rel="next"' not in next_link:
            break
        page += 1
    return days, total


# --------------------------------------------------------------------------- #
# history (docs/stats/history.json)
# --------------------------------------------------------------------------- #
def load_history() -> dict:
    if HISTORY.exists():
        try:
            data = json.loads(HISTORY.read_text(encoding="utf-8"))
            if isinstance(data, dict):
                return data
        except Exception as exc:  # corrupt file -> start over instead of crashing the job
            print(f"warning: ignoring unreadable history ({exc})", file=sys.stderr)
    return {}


def merge_history(history: dict, views: dict | None, stars: dict | None, star_total: int | None) -> dict:
    old_views = {d: {"count": int(v.get("count", 0)), "uniques": int(v.get("uniques", 0))} for d, v in (history.get("views") or {}).items()}
    old_stars = {d: int(n) for d, n in (history.get("star_days") or {}).items()}
    hist = {
        "schema": 1,
        "updated_at": history.get("updated_at", ""),
        "views": dict(history.get("views") or {}),
        "star_days": dict(history.get("star_days") or {}),
    }
    if views is not None:
        for day, row in views.items():
            hist["views"][day] = {"count": int(row["count"]), "uniques": int(row["uniques"])}
    if stars is not None:
        # refresh the whole star timeline every run (un-stars / new stars both reflected)
        hist["star_days"] = {d: int(n) for d, n in sorted(stars.items())}
        hist["star_total"] = int(star_total or 0)
    else:
        hist["star_total"] = int(history.get("star_total") or sum(hist["star_days"].values()))
    hist["views"] = {d: hist["views"][d] for d in sorted(hist["views"])}
    hist["star_days"] = {d: hist["star_days"][d] for d in sorted(hist["star_days"])}
    if views is not None or stars is not None:
        data_changed = (
            hist["views"] != old_views
            or hist["star_days"] != old_stars
            or hist["star_total"] != int(history.get("star_total") or 0)
        )
        # keep the old timestamp when the numbers did not move, so the daily job only commits real changes
        if data_changed or not hist["updated_at"]:
            hist["updated_at"] = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    return hist


def save_history(hist: dict) -> None:
    HISTORY.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(hist, ensure_ascii=False, indent=1) + "\n"
    HISTORY.write_text(text, encoding="utf-8", newline="\n")


# --------------------------------------------------------------------------- #
# small helpers
# --------------------------------------------------------------------------- #
def parse_day(s: str) -> date:
    return date.fromisoformat(s)


def fmt_md(d: date) -> str:
    return d.strftime("%m-%d")


def fmt_since(s: str) -> str:
    d = parse_day(s)
    return d.strftime("%Y-%m-%d") if d.year != date.today().year else fmt_md(d)


def fmt_num(n: int) -> str:
    return f"{n:,}"


def est_w(s: str, size: float) -> float:
    w = 0.0
    for ch in s:
        if ch == " ":
            w += 0.30 * size
        elif ord(ch) > 0x2E80:
            w += 1.0 * size
        elif ch in ".,:;|!'ilI1":
            w += 0.32 * size
        else:
            w += 0.57 * size
    return w


def nice_scale(v: int):
    """Integer axis top + step giving about 4 grid rows."""
    v = max(1, int(v))
    raw = v / 4.0
    mag = 10 ** math.floor(math.log10(raw))
    step = 1
    for m in (1, 2, 5, 10):
        cand = m * mag
        if cand >= raw and cand >= 1:
            step = int(math.ceil(cand))
            break
    top = step * int(math.ceil(v / step))
    return top, step


def text(x, y, s, size=12, fill=C_TEXT, weight="400", anchor="start", ls="0"):
    extra = f' letter-spacing="{ls}"' if ls != "0" else ""
    return (
        f'<text x="{x:.1f}" y="{y:.1f}" font-family="{FONT}" font-size="{size}" '
        f'font-weight="{weight}" fill="{fill}" text-anchor="{anchor}"{extra}>{escape(str(s))}</text>'
    )


# --------------------------------------------------------------------------- #
# SVG rendering
# --------------------------------------------------------------------------- #
def render_card_shell(lang: str, hist: dict, today: date) -> list[str]:
    s = STR[lang]
    out = []
    out.append(f'<rect x="0.5" y="0.5" width="{W - 1}" height="{H - 1}" rx="16" fill="#ffffff" stroke="{C_OUTLINE}"/>')
    out.append(text(24, 35, s["page_title"], 18, C_TEXT, "700"))
    out.append(text(W - 24, 34, s["updated"].format(date=today.strftime("%Y-%m-%d")), 11, C_SUB, "400", "end"))
    for x in (20, 448):
        out.append(f'<rect x="{x}" y="56" width="412" height="316" rx="16" fill="{C_CARD}"/>')
    return out


def render_views(lang: str, hist: dict, today: date) -> list[str]:
    s = STR[lang]
    out = []
    views = {k: v for k, v in hist.get("views", {}).items()}
    latest = parse_day(max(views)) if views else today
    days = [latest - timedelta(days=WINDOW_DAYS - 1 - i) for i in range(WINDOW_DAYS)]
    series = [(d, int(views.get(d.isoformat(), {}).get("count", 0)), int(views.get(d.isoformat(), {}).get("uniques", 0))) for d in days]
    total = sum(r[1] for r in series)
    peak = max([r[1] for r in series] or [0])
    avg = total / float(WINDOW_DAYS)
    all_total = sum(int(v.get("count", 0)) for v in views.values())
    since = fmt_since(min(views)) if views else fmt_md(latest)

    cx0, cw = 20, 412
    lx = cx0 + 24
    out.append(text(lx, 90, s["views_title"], 13, C_SUB, "600"))
    out.append(text(lx, 146, fmt_num(total), 40, C_TEXT, "700"))
    sub = s["views_sub"].format(avg=f"{avg:.0f}", peak=peak)
    out.append(text(lx + est_w(fmt_num(total), 40) + 10, 146, sub, 13, C_SUB))

    # legend (top-right of the card): blue bar swatch = daily views, green dot = daily uniques
    lw_view = est_w(s["legend_views"], 11)
    lw_uniq = est_w(s["legend_uniques"], 11)
    leg_w = 13 + lw_view + 14 + 9 + lw_uniq
    lx0 = cx0 + cw - 24 - leg_w
    out.append(f'<rect x="{lx0:.1f}" y="81" width="8" height="8" rx="2" fill="{C_BLUE}"/>')
    out.append(text(lx0 + 12, 90, s["legend_views"], 11, C_SUB))
    lx1 = lx0 + 12 + lw_view + 14
    out.append(f'<circle cx="{lx1 + 3:.1f}" cy="85" r="3" fill="{C_GREEN}"/>')
    out.append(text(lx1 + 11, 90, s["legend_uniques"], 11, C_SUB))

    # plot area
    px0, px1, py0, py1 = 66.0, 408.0, 176.0, 326.0
    top, step = nice_scale(peak)
    pw, ph = px1 - px0, py1 - py0

    ticks = list(range(0, top + 1, step))
    for t in ticks:
        y = py1 - (t / top) * ph
        col = "#d2d2d7" if t == 0 else C_GRID
        out.append(f'<line x1="{px0:.1f}" y1="{y:.1f}" x2="{px1:.1f}" y2="{y:.1f}" stroke="{col}" stroke-width="1"/>')
        out.append(text(px0 - 8, y + 3.5, fmt_num(t), 10, C_MUTED, "400", "end"))

    slot = pw / WINDOW_DAYS
    bar_w = min(13.0, slot * 0.56)
    pts = []
    for i, (d, cnt, uniq) in enumerate(series):
        cx = px0 + slot * (i + 0.5)
        if cnt > 0:
            h = max(2.0, (cnt / top) * ph)
            out.append(
                f'<rect x="{cx - bar_w / 2:.1f}" y="{py1 - h:.1f}" width="{bar_w:.1f}" height="{h:.1f}" '
                f'rx="{min(3.0, bar_w / 2):.1f}" fill="{C_BLUE}" fill-opacity="0.92"/>'
            )
        uy = py1 - (uniq / top) * ph if uniq > 0 else py1
        pts.append((cx, uy))

    out.append(
        '<polyline points="'
        + " ".join(f"{x:.1f},{y:.1f}" for x, y in pts)
        + f'" fill="none" stroke="{C_GREEN}" stroke-width="2" stroke-linejoin="round" stroke-linecap="round"/>'
    )
    for x, y in pts:
        out.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="2.4" fill="#ffffff" stroke="{C_GREEN}" stroke-width="1.6"/>')

    for idx, anchor, tx in ((0, "start", px0), (WINDOW_DAYS // 2, "middle", (px0 + px1) / 2), (WINDOW_DAYS - 1, "end", px1)):
        out.append(text(tx, 344, fmt_md(series[idx][0]), 10, C_MUTED, "400", anchor))

    out.append(text(lx, 362, s["views_note"].format(total=fmt_num(all_total), since=since), 10.5, C_MUTED))
    return out


def render_stars(lang: str, hist: dict, today: date) -> list[str]:
    s = STR[lang]
    out = []
    star_days = {k: int(v) for k, v in (hist.get("star_days") or {}).items()}
    total = int(hist.get("star_total") or sum(star_days.values()))
    first = parse_day(min(star_days)) if star_days else today
    start = min(first, today - timedelta(days=WINDOW_DAYS - 1))
    n_days = (today - start).days + 1
    cum = 0
    xs, ys = [], []
    px0, px1, py0, py1 = 494.0, 836.0, 176.0, 326.0
    top, step = nice_scale(max(total, 1))
    pw, ph = px1 - px0, py1 - py0

    cx0 = 448
    lx = cx0 + 24
    out.append(text(lx, 90, s["stars_title"], 13, C_SUB, "600"))
    out.append(text(lx, 146, fmt_num(total), 40, C_TEXT, "700"))
    sub = s["stars_sub"].format(since=fmt_md(first) if star_days else fmt_md(today))
    out.append(text(lx + est_w(fmt_num(total), 40) + 10, 146, sub, 13, C_SUB))

    ticks = list(range(0, top + 1, step))
    for t in ticks:
        y = py1 - (t / top) * ph
        col = "#d2d2d7" if t == 0 else C_GRID
        out.append(f'<line x1="{px0:.1f}" y1="{y:.1f}" x2="{px1:.1f}" y2="{y:.1f}" stroke="{col}" stroke-width="1"/>')
        out.append(text(px0 - 8, y + 3.5, fmt_num(t), 10, C_MUTED, "400", "end"))

    for i in range(n_days):
        d = start + timedelta(days=i)
        cum += star_days.get(d.isoformat(), 0)
        x = px0 + (i / max(1, n_days - 1)) * pw if n_days > 1 else px1
        y = py1 - (cum / top) * ph
        xs.append(x)
        ys.append(y)

    line = [f"M {xs[0]:.1f},{ys[0]:.1f}"]
    for i in range(1, n_days):
        line.append(f"H {xs[i]:.1f}")
        line.append(f"V {ys[i]:.1f}")
    line_d = " ".join(line)
    area_d = line_d + f" L {xs[-1]:.1f},{py1:.1f} L {xs[0]:.1f},{py1:.1f} Z"

    out.append(
        f'<path d="{area_d}" fill="url(#gStars)" stroke="none"/>'
        f'<path d="{line_d}" fill="none" stroke="{C_BLUE}" stroke-width="2.2" stroke-linejoin="round" stroke-linecap="round"/>'
    )
    if total > 0:
        out.append(f'<circle cx="{xs[-1]:.1f}" cy="{ys[-1]:.1f}" r="4" fill="{C_BLUE}" stroke="#ffffff" stroke-width="2"/>')

    for idx, anchor, tx in ((0, "start", px0), ((n_days - 1) // 2, "middle", (px0 + px1) / 2), (n_days - 1, "end", px1)):
        d = start + timedelta(days=idx)
        out.append(text(tx, 344, fmt_md(d), 10, C_MUTED, "400", anchor))

    out.append(text(lx, 362, s["stars_note"], 10.5, C_MUTED))
    return out


def render_svg(lang: str, hist: dict) -> str:
    s = STR[lang]
    updated = str(hist.get("updated_at") or "")
    try:
        today = datetime.strptime(updated, "%Y-%m-%dT%H:%M:%SZ").date()
    except Exception:
        today = date.today()

    parts = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" '
        f'role="img" aria-label="{escape(s["aria"])}">',
        f"  <title>{escape(s['aria'])}</title>",
        "  <defs>",
        '    <linearGradient id="gStars" x1="0" y1="0" x2="0" y2="1">',
        f'      <stop offset="0" stop-color="{C_BLUE}" stop-opacity="0.28"/>',
        f'      <stop offset="1" stop-color="{C_BLUE}" stop-opacity="0.02"/>',
        "    </linearGradient>",
        "  </defs>",
    ]
    parts += render_card_shell(lang, hist, today)
    parts += render_views(lang, hist, today)
    parts += render_stars(lang, hist, today)
    parts.append("</svg>")
    return "\n".join(parts) + "\n"


# --------------------------------------------------------------------------- #
# main
# --------------------------------------------------------------------------- #
def main() -> int:
    ap = argparse.ArgumentParser(description="Update README stats charts (views + stars).")
    ap.add_argument("--repo", default=os.environ.get("GITHUB_REPOSITORY") or DEFAULT_REPO)
    ap.add_argument("--offline", action="store_true", help="render from docs/stats/history.json without calling the API")
    args = ap.parse_args()

    history = load_history()
    views = stars = None
    star_total = None
    if not args.offline:
        token = os.environ.get("STATS_TOKEN") or os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN") or ""
        if not token:
            print("error: no token (set STATS_TOKEN, GH_TOKEN or GITHUB_TOKEN)", file=sys.stderr)
            return 2
        views = fetch_views(args.repo, token)
        stars, star_total = fetch_stargazers(args.repo, token)
        print(f"fetched: views days={len(views)} star_days={len(stars)} stars={star_total}")
    elif not history:
        print("error: --offline needs an existing docs/stats/history.json", file=sys.stderr)
        return 2

    hist = merge_history(history, views, stars, star_total)
    if not args.offline:
        save_history(hist)

    IMAGES.mkdir(parents=True, exist_ok=True)
    for lang in ("zh", "en"):
        svg = render_svg(lang, hist)
        (IMAGES / f"stats-{lang}.svg").write_text(svg, encoding="utf-8", newline="\n")

    v = hist["views"]
    total_views = sum(int(x.get("count", 0)) for x in v.values())
    print(
        f"ok: views_total={total_views} (days={len(v)})  stars={hist.get('star_total', 0)}  "
        f"-> docs/images/stats-zh.svg, docs/images/stats-en.svg"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
