# -*- coding: utf-8 -*-
r"""生成 2CAN Android APK 内嵌的蓝牙控制页（原生 BLE 桥接版）。

读取 E:\tesla-fsd\t2can-waveshare-2ch\dashboard_source.html（主题 CSS 仍内联），
注入 web\ble_control_bridge_android.js，输出到
android-src\app\src\main\assets\ble_control.html。
"""
from pathlib import Path
import hashlib
import re
import sys

here = Path(__file__).resolve().parent
root = here.parent                      # ...\android-ble
fw = root.parent                        # ...\t2can-waveshare-2ch
src = fw / 'dashboard_source.html'
bridge = here / 'ble_control_bridge_android.js'
out_asset = root / 'android-src' / 'app' / 'src' / 'main' / 'assets' / 'ble_control.html'

TITLE = 'S3-2CAN-V1.0 · 蓝牙控制（Android）'

ANDROID_CSS = """
<style id="t2android-style">
  html, body { overscroll-behavior: none; -webkit-tap-highlight-color: transparent; }
  #promoModal { display: none !important; }
  body { -webkit-user-select: none; user-select: none; -webkit-touch-callout: none; }
  input, textarea, select, [contenteditable="true"] { -webkit-user-select: text; user-select: text; }
  button, .btn, .tab, a { touch-action: manipulation; }
  #bleBar { max-width: calc(100vw - 16px); }
  @media (min-width: 600px) {
    #bleBar { right: 16px; bottom: calc(94px + env(safe-area-inset-bottom, 0px)); }
  }
</style>
"""


def main() -> int:
    html = src.read_bytes().decode('utf-8')
    js = bridge.read_bytes().decode('utf-8')
    if '<script id="t2ble-bridge-android">' in html:
        print('source already injected? abort')
        return 1
    html, n = re.subn(r'<title>.*?</title>', '<title>' + TITLE + '</title>', html, count=1, flags=re.S)
    if n != 1:
        print('title tag not found')
        return 1
    repl = [
        ('请重新连接 T-2CAN Wi-Fi。控制面板会自动重试。',
         '请点击右下角「连接蓝牙」连接板子（JIANG-2CAN），连接成功后页面会自动刷新。'),
        # 板子重启/重连后 dashboard 用 location.replace('/?resume=...') 回到首页；
        # App 是 file:// 本地资源页，替换成刷新本地页（bridge 提供 __t2bleResume）。
        ("location.replace('/?resume='+Date.now()+(opts.otaSuccess?'&ota=1':''))",
         "(window.__t2bleResume?window.__t2bleResume(opts):location.replace('/?resume='+Date.now()+(opts.otaSuccess?'&ota=1':'')))"),
        # 产品介绍弹窗（/pics/*.jpg 离线不存在）：App 内不再弹出，也不给 body 加 promoOpen（会锁页面滚动）。
        ("promoShown=true;promoModal.classList.add('show');document.body.classList.add('promoOpen')",
         "promoShown=true;promoModal.classList.remove('show');document.body.classList.remove('promoOpen')"),
    ]
    for old, new in repl:
        if old not in html:
            print('WARN: text not found for replacement:', old[:24])
        else:
            html = html.replace(old, new)
    m = re.search(r'<body[^>]*>', html)
    if not m:
        print('<body> not found')
        return 1
    inject = (m.group(0) + '\n' + ANDROID_CSS + '\n<script id="t2ble-bridge-android">\n' + js + '\n</script>\n')
    html = html[:m.start()] + inject + html[m.end():]
    out_asset.parent.mkdir(parents=True, exist_ok=True)
    data = html.encode('utf-8')
    out_asset.write_bytes(data)
    sha = hashlib.sha256(data).hexdigest()
    print('asset  :', out_asset, len(data))
    print('sha256 :', sha)
    checks = [
        ('bridge script', '<script id="t2ble-bridge-android">' in html),
        ('T2Native', 'window.T2Native' in html),
        ('android style', 't2android-style' in html),
        ('title', TITLE in html),
        ('ble hint text', '请点击右下角「连接蓝牙」连接板子' in html),
        ('ble name', "devName = 'JIANG-2CAN'" in html),
    ]
    ok = True
    for name, cond in checks:
        print('  %-14s %s' % (name, 'OK' if cond else 'MISSING'))
        ok = ok and cond
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
