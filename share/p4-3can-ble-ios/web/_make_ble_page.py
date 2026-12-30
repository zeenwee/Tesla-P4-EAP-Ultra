# -*- coding: utf-8 -*-
"""2026-12-27：生成「蓝牙控制页」——同一份面板 UI，所有 /api/ 请求改走 BLE，离线/热点不可用时也能完整控制。"""
from pathlib import Path
import hashlib

root = Path(r'E:\tesla-fsd\p4can-pure-edition-ethm')
src = root / 'P4-CAN-Universal-v3.29.3' / 'dashboard_source.html'
bridge = root / 'build' / 'ble_control_bridge.js'
out_build = root / 'build' / 'ble_control.html'
out_release = root / 'release' / 'P4-3CAN-BLE控制页.html'

html = src.read_bytes().decode('utf-8')
js = bridge.read_bytes().decode('utf-8')
assert '</script' not in js.lower(), 'bridge js must not contain </script>'
assert '<body>' in html

title_old = '<title>P4-3CAN-ETH-WIFI-V2.0</title>'
title_new = '<title>P4-3CAN-ETH-WIFI-V2.0 · 蓝牙控制页</title>'
assert html.count(title_old) == 1
html = html.replace(title_old, title_new, 1)

marker = '<body>'
assert html.count(marker) == 1
injected = (
    '<body>\n'
    '<!-- 2026-12-27 蓝牙控制页：由 build/_make_ble_page.py 注入（面板 UI 不变，/api/ 请求走 Web Bluetooth） -->\n'
    '<script id="p4ble-bridge">\n' + js + '\n</script>\n'
)
html = html.replace(marker, injected, 1)

data = html.encode('utf-8')
out_build.parent.mkdir(parents=True, exist_ok=True)
out_build.write_bytes(data)
out_release.parent.mkdir(parents=True, exist_ok=True)
out_release.write_bytes(data)
print('ble page  :', out_build, len(data), hashlib.sha256(data).hexdigest()[:16])
print('ble page  :', out_release, len(data))
