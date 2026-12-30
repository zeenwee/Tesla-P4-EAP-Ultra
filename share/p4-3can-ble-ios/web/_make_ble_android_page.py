# -*- coding: utf-8 -*-
"""2026-12-27：生成 Android APK 内嵌的控制页（原生 BLE 桥接版）。
读取 P4-CAN-Universal-v3.29.3\\dashboard_source.html，注入 build\\ble_control_bridge_android.js，
输出到 android-apk\\app\\src\\main\\assets\\ble_control.html 与 release\\P4-3CAN-BLE控制-Android网页版.html。
"""
from pathlib import Path
import hashlib
import re
import sys

root = Path(r'E:\tesla-fsd\p4can-pure-edition-ethm')
src = root / 'P4-CAN-Universal-v3.29.3' / 'dashboard_source.html'
bridge = root / 'build' / 'ble_control_bridge_android.js'
out_asset = root / 'android-apk' / 'app' / 'src' / 'main' / 'assets' / 'ble_control.html'
out_release = root / 'release' / 'P4-3CAN-BLE控制-Android网页版.html'

TITLE = 'P4-3CAN-ETH-WIFI-V2.0 · 蓝牙控制（Android）'

ANDROID_CSS = """
<style id="p4android-style">
  html, body { overscroll-behavior: none; -webkit-tap-highlight-color: transparent; }
  body { -webkit-user-select: none; user-select: none; -webkit-touch-callout: none; }
  input, textarea, select, [contenteditable="true"] { -webkit-user-select: text; user-select: text; }
  button, .btn, .tab, a { touch-action: manipulation; }
  #bleBar { max-width: calc(100vw - 16px); }
  /* 折叠屏内屏/平板等宽屏：面板多列布局不再被挤压；窄屏（外屏）保持单列 */
  @media (min-width: 600px) {
    #bleBar { right: 16px; bottom: calc(94px + env(safe-area-inset-bottom, 0px)); }
  }
</style>
"""


def main() -> int:
    html = src.read_bytes().decode('utf-8')
    js = bridge.read_bytes().decode('utf-8')
    if '<script id="p4ble-bridge-android">' in html:
        print('source already injected? abort')
        return 1
    # 改标题
    html, n = re.subn(r'<title>.*?</title>', '<title>' + TITLE + '</title>', html, count=1, flags=re.S)
    if n != 1:
        print('title tag not found')
        return 1
    # 首配页在「蓝牙未连接 → 读配置状态失败」时的提示改为蓝牙说法
    repl = [
        ('请确认手机仍连接 JIANG-P4-3can 的 Wi-Fi，然后重新检查配置状态。',
         '请点击右下角「连接蓝牙」连接板子（JIANG-P4-3can），连接成功后页面会自动刷新。'),
        ("'无法读取配置状态：' + options.error + '。请检查与设备的网络连接后重试。'",
         "'无法读取配置状态：' + options.error + '。请连接蓝牙后重试。'"),
    ]
    for old, new in repl:
        if old not in html:
            print('WARN: text not found for replacement:', old[:24])
        else:
            html = html.replace(old, new)
    # 注入 Android 样式 + 桥接脚本到 <body> 之后
    m = re.search(r'<body[^>]*>', html)
    if not m:
        print('<body> not found')
        return 1
    inject = (m.group(0) + '\n' + ANDROID_CSS + '\n<script id="p4ble-bridge-android">\n' + js + '\n</script>\n')
    html = html[:m.start()] + inject + html[m.end():]
    out_asset.parent.mkdir(parents=True, exist_ok=True)
    data = html.encode('utf-8')
    out_asset.write_bytes(data)
    out_release.parent.mkdir(parents=True, exist_ok=True)
    out_release.write_bytes(data)
    sha = hashlib.sha256(data).hexdigest()
    print('asset  :', out_asset, len(data))
    print('release:', out_release, len(data))
    print('sha256 :', sha)
    # 自检：关键点存在
    checks = [
        ('bridge script', '<script id="p4ble-bridge-android">' in html),
        ('P4Native', 'window.P4Native' in html),
        ('android style', 'p4android-style' in html),
        ('title', TITLE in html),
        ('ble hint text', '请点击右下角「连接蓝牙」连接板子' in html),
    ]
    ok = True
    for name, cond in checks:
        print('  %-14s %s' % (name, 'OK' if cond else 'MISSING'))
        ok = ok and cond
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
