# -*- coding: utf-8 -*-
"""P4CAN-PureEdition ETH 版烧录脚本（ESP32-P4-ETH-M，esptool）。

用法（包内）:
  python tools/flash.py                                # 交互问串口号与固件版本，整片烧录 merged.bin
  python tools/flash.py --port COM7 --variant rev3-c5  # ESP32-P4-WIFI6-DB（ESP32-C5 无线板，32MB）整片烧录
  python tools/flash.py --port COM5 --variant rev3     # C6 无线板（16MB Flash）整片烧录（0x0，清空 NVS）
  python tools/flash.py --port COM5 --variant eth      # ETH-M 有线板（= rev3-c5，32MB）整片烧录
  python tools/flash.py --port COM5 --variant rev3 --app-only   # 只烧 app（0x10000），保留 NVS 配置
  python tools/flash.py --port COM5 --variant rev3 --erase      # 先整片擦除再烧
"""
import argparse, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
BAUD = '460800'
APP_BIN = 'P4-CAN-Universal-v3.29.3.ino.bin'
MERGED_BIN = 'P4-CAN-Universal-v3.29.3.ino.merged.bin'


def find_esptool():
    cands = [
        os.path.join(HERE, 'esptool.exe'),
        os.path.join(HERE, '..', '..', 'toolchain', 'esptool531', 'esptool-windows-amd64', 'esptool.exe'),
    ]
    for c in cands:
        if os.path.isfile(c):
            return os.path.abspath(c)
    return None


def find_fw(variant, app_only):
    """返回 (app_bin, merged_bin)。包内布局优先，其次开发工程 build/local。"""
    proj = os.path.abspath(os.path.join(HERE, '..'))
    pkg = os.path.join(proj, 'firmware', variant)
    dev = os.path.join(proj, 'build', 'local', variant)
    for d in (pkg, dev):
        app = os.path.join(d, 'app.bin')
        if not os.path.isfile(app):
            app = os.path.join(d, APP_BIN)
        merged = os.path.join(d, 'merged.bin')
        if not os.path.isfile(merged):
            merged = os.path.join(d, MERGED_BIN)
        if app_only and os.path.isfile(app):
            return app, merged
        if (not app_only) and os.path.isfile(merged):
            return app, merged
    return None, None


def run(cmd):
    print('>', ' '.join(cmd))
    return subprocess.call(cmd)


def main():
    ap = argparse.ArgumentParser(description='P4CAN-PureEdition ETH flasher')
    ap.add_argument('--port', default='', help='串口，例如 COM5')
    ap.add_argument('--variant', choices=['rev3', 'legacy', 'rev3-c5', 'eth'], default='',
                    help='rev3-c5=C5 无线板或 ETH-M 有线板（32MB）；rev3=C6 无线板（16MB）；eth=ETH-M 有线板（= rev3-c5 别名）；legacy=prev3 旧板')
    ap.add_argument('--baud', default=BAUD)
    ap.add_argument('--app-only', action='store_true', help='只烧 app（0x10000），保留 NVS')
    ap.add_argument('--erase', action='store_true', help='先整片擦除')
    args = ap.parse_args()

    port = args.port.strip()
    if not port:
        port = input('串口号（设备管理器里的 COM，例如 COM5）: ').strip()
    variant = args.variant
    if not variant:
        v = input('板型 [1=C5 无线板(rev3-c5, 32MB) / 2=C6 无线板(rev3, 16MB) / 3=ETH-M 有线板(rev3-c5, 32MB) / 4=legacy prev3 旧板]（默认 2）: ').strip()
        variant = {'1': 'rev3-c5', '3': 'rev3-c5', '4': 'legacy'}.get(v, 'rev3')
    if variant == 'eth':
        variant = 'rev3-c5'  # ETH-M 有线板（32MB）用 rev3-c5；rev3 现为 16MB，只给 C6 无线板
    if not port:
        print('缺少串口号')
        return 2

    esptool = find_esptool()
    if not esptool:
        print('找不到 esptool.exe（应在本脚本同目录或工程 toolchain 下）')
        return 2
    app, merged = find_fw(variant, args.app_only)
    if (args.app_only and not app) or ((not args.app_only) and not merged):
        print('找不到固件文件：variant=%s app_only=%s' % (variant, args.app_only))
        return 2

    base = [esptool, '--chip', 'esp32p4', '-p', port, '-b', args.baud]
    if (not args.app_only) and args.erase:
        if run(base + ['erase_flash']) != 0:
            return 1
    if args.app_only:
        rc = run(base + ['write_flash', '0x10000', app])
    else:
        rc = run(base + ['write_flash', '0x0', merged])
    if rc == 0:
        print('烧录完成。ETH-M 板：浏览器访问串口/网口得到的 IP（直连兜底 http://192.168.77.1/）；')
        print('            Wi-Fi 板：连热点 JIANG-P4-3can（默认密码 12345678），访问 http://192.168.4.1/')
    return rc


if __name__ == '__main__':
    sys.exit(main())
