#!/usr/bin/env python3
"""Build an offline preview of the dashboard with the start-up splash.

Preview-only: it injects the demo API mock and points the splash image URLs at
local copies so the page can be opened without the device.
"""
import argparse
import base64
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets" / "dashboard"


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("output", type=Path)
    ap.add_argument("--standalone", action="store_true",
                    help="inline the splash images so the file opens on its own")
    args = ap.parse_args()

    out_dir = args.output.parent
    out_dir.mkdir(parents=True, exist_ok=True)
    inline = {}
    for name in ("prompt_closed.jpg", "prompt_open.jpg"):
        if args.standalone:
            inline[name] = base64.b64encode((ASSETS / name).read_bytes()).decode("ascii")
        else:
            shutil.copyfile(ASSETS / name, out_dir / name)

    html = (ROOT / "dashboard_source.html").read_text(encoding="utf-8")
    mock = (ROOT / "tools" / "demo_api_snippet.js").read_text(encoding="utf-8")

    html = html.replace(
        "</head>",
        '<script id="preview-api">\n' + mock + "</script>\n</head>", 1)

    # The firmware serves the splash images from its own HTTP routes; the
    # preview reads the local copies instead.
    html = html.replace('"/pics/prompt_closed.jpg"', '"prompt_closed.jpg"')
    html = html.replace('"/pics/prompt_open.jpg"', '"prompt_open.jpg"')
    if inline:
        html = html.replace('"prompt_closed.jpg"', f'"data:image/jpeg;base64,{inline["prompt_closed.jpg"]}"')
        html = html.replace('"prompt_open.jpg"', f'"data:image/jpeg;base64,{inline["prompt_open.jpg"]}"')

    driver = """<script id="t2can-preview-driver">
(()=>{
  const q=new URLSearchParams(location.search);
  const t=q.get('theme');
  if(t&&window.t2Theme)window.t2Theme.setMode(t);
  if(q.get('noPromo')==='1')setTimeout(()=>{try{promoHide()}catch(e){}},400);
  if(q.get('probe')==='1')setTimeout(()=>{
    const r=n=>{const e=document.querySelector(n);if(!e)return null;const b=e.getBoundingClientRect();
      return n+':'+Math.round(b.x)+'..'+Math.round(b.right)+' w'+Math.round(b.width);};
    const el=document.querySelector('.promoSub');
    if(el)el.textContent=[innerWidth,document.documentElement.clientWidth,
      r('.promoBox'),r('.promoBody'),r('.promoBody img'),r('.promoClose')].join(' | ');
  },900);
})();
</script>
"""
    html = html.replace("</head>", driver + "</head>", 1)

    args.output.write_text(html, encoding="utf-8")
    print(f"preview={args.output} bytes={args.output.stat().st_size}")


if __name__ == "__main__":
    main()
