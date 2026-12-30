# -*- coding: utf-8 -*-
"""Assemble release package for p4can-pure-edition-ethm and verify images."""
import hashlib, json, os, shutil, sys, zipfile
from build_identity import checked_pair, firmware_name

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ESPTOOL = os.path.join(os.path.dirname(ROOT), 'toolchain', 'esptool531', 'esptool-windows-amd64', 'esptool.exe')
VARIANTS = ('rev3', 'legacy')
SRC_BIN = 'P4-CAN-Universal-v3.29.3.ino.bin'
SRC_MERGED = 'P4-CAN-Universal-v3.29.3.ino.merged.bin'
SRC_BOOT = 'P4-CAN-Universal-v3.29.3.ino.bootloader.bin'
SRC_PART = 'P4-CAN-Universal-v3.29.3.ino.partitions.bin'


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def verify_images(v, app, merged):
    ok = True
    size = os.path.getsize(merged)
    # 2026-12-27：rev3/legacy（C6 无线板）改 16MB Flash；rev3-c5 才 32MB（本脚本只打 rev3/legacy 对）
    if size != 16 * 1024 * 1024:
        print('[FAIL] %s merged size = %d' % (v, size)); ok = False
    data = open(merged, 'rb').read(0x10010)
    if data[0x2000] != 0xE9:
        print('[FAIL] %s bootloader magic missing @0x2000' % v); ok = False
    if data[0x8000:0x8002] != b'\xAA\x50':
        print('[FAIL] %s partition table magic missing @0x8000' % v); ok = False
    if data[0x10000] != 0xE9:
        print('[FAIL] %s app magic missing @0x10000' % v); ok = False
    ab = open(app, 'rb').read()
    if ab[0] != 0xE9:
        print('[FAIL] %s app image magic' % v); ok = False
    # 通用固件：同一镜像同时包含 ETH-M（以太网）与 Wi-Fi/BLE（ESP-Hosted）两套后端 + 板型自动识别
    for marker, desc in (
        (firmware_name().encode('ascii'), 'fw version'),
        ('以太网'.encode('utf-8'), 'ETH compat string'),
        (b'[ETH] DHCP IP', 'eth dhcp log'),
        (b'[ETH] DHCP timeout', 'eth fallback log'),
        (b'192.168.77.1/30', 'eth fallback addr'),
        (b'[BOARD] PHY probe', 'board PHY probe'),
        (b'[BOARD] hosted probe', 'board hosted probe'),
        (b'[BOARD] type=', 'board type log'),
        (b'[P4-CAN WiFi] Starting ESP-Hosted', 'hosted wifi task log'),
        (b'[P4-CAN WiFi] Slave=', 'ESP-Hosted pins log'),
        (b'00003d46-87d2-479e-7e45-8551415a6de1', 'S3XY BLE service UUID'),
    ):
        if marker not in ab:
            print('[FAIL] %s missing %s marker: %r' % (v, desc, marker)); ok = False
    if b'P4CAN-C6-OTA' in ab:
        print('[FAIL] %s contains old C6 marker' % v); ok = False
    print('[%s] %s: app=%d B merged=%d B sha256(app)=%s' % ('OK' if ok else 'FAIL', v, len(ab), size, sha256(app)[:16]))
    return ok


def main():
    pair = checked_pair()
    PKG_NAME = firmware_name() + '-' + pair['rev3']['stamp']
    REL_DIR = os.path.join(ROOT, 'release', PKG_NAME)
    ZIP_PATH = REL_DIR + '.zip'
    if os.path.exists(REL_DIR) or os.path.exists(ZIP_PATH):
        raise FileExistsError('Refusing to overwrite an existing release: ' + PKG_NAME)
    os.makedirs(os.path.join(REL_DIR, 'firmware'))
    os.makedirs(os.path.join(REL_DIR, 'tools'))
    all_ok = True

    for v in VARIANTS:
        src = os.path.join(ROOT, 'build', 'local', v)
        mapping = {
            SRC_BIN: 'app.bin',
            SRC_BOOT: 'bootloader.bin',
            SRC_PART: 'partitions.bin',
            SRC_MERGED: 'merged.bin',
        }
        dst = os.path.join(REL_DIR, 'firmware', v)
        os.makedirs(dst, exist_ok=True)
        for s, d in mapping.items():
            sp = os.path.join(src, s)
            if not os.path.isfile(sp):
                print('[FAIL] missing build output:', sp); all_ok = False; continue
            shutil.copy2(sp, os.path.join(dst, d))
        if not all_ok:
            continue
        all_ok = verify_images(v, os.path.join(dst, 'app.bin'), os.path.join(dst, 'merged.bin')) and all_ok

    if not all_ok:
        print('verification failed'); return 1

    shutil.copy2(os.path.join(ROOT, 'tools', 'flash.py'), os.path.join(REL_DIR, 'tools', 'flash.py'))
    if os.path.isfile(ESPTOOL):
        shutil.copy2(ESPTOOL, os.path.join(REL_DIR, 'tools', 'esptool.exe'))
    else:
        print('[WARN] esptool.exe not found at', ESPTOOL)
    shutil.copy2(os.path.join(ROOT, 'README.md'), os.path.join(REL_DIR, 'README.md'))

    with open(os.path.join(REL_DIR, 'build-info.json'), 'w', encoding='utf-8', newline='\n') as out:
        json.dump(pair, out, ensure_ascii=False, indent=2)
    lines = [firmware_name() + '  通用固件：单固件自动识别板型',
             '构建开始：' + pair['rev3']['startedAt'], '界面 SHA256：' + pair['rev3']['uiSha256'],
             '离车泊入：无独立车端许可，仅提供信号监测，不能作为离车依据。']
    for v, info in pair.items():
        if sha256(os.path.join(REL_DIR, 'firmware', v, 'app.bin')) != info['appSha256']:
            raise ValueError('App changed during packaging: ' + v)
        lines.append('构建编号：' + info['buildId'] + '  ELF SHA256：' + info['elfSha256'])
    lines.append('基线: ldchenzee/P4CAN-PureEdition -> src/P4-CAN-Universal-v3.29.3 (v3.29.3)')
    lines.append('支持板型（同一固件，开机自动识别，结果缓存 NVS p4board/type）:')
    lines.append('  ETH-M   : Waveshare ESP32-P4-ETH-M（板载 IP101 以太网，CAN 2/20 3/21 4/22）')
    lines.append('            DHCP；15 秒无租约自动固定 IP 兜底 192.168.77.1/30（电脑设 192.168.77.2/30）')
    lines.append('  Wi-Fi C6: ESP32-P4 + C6 ESP-Hosted（Wi-Fi 热点/中继/BLE，CAN 2/20 3/21 4/22）')
    lines.append('  Wi-Fi C5: ESP32-P4 + C5 ESP-Hosted（同上，SDIO 20MHz，CAN 2/20 3/21 4/22）')
    lines.append('  强制覆盖: POST /api/system/board?force=0|1|2|3（0 自动 1 ETH-M 2 C6 3 C5，重启生效）')
    lines.append('')
    lines.append('固件变体（芯片版本）:')
    lines.append('  rev3   = ChipVariant=postv3（ESP32-P4 post-v3 芯片，多数新板）')
    lines.append('  legacy = ChipVariant=prev3（ESP32-P4 prev3 旧芯片）')
    lines.append('两个版本分区相同: app3M_fat9M_16MB, 16MB Flash (C6 无线板), PSRAM enabled, USB CDC on boot')
    lines.append('')
    for v in VARIANTS:
        for d in ('app.bin', 'bootloader.bin', 'partitions.bin', 'merged.bin'):
            p = os.path.join(REL_DIR, 'firmware', v, d)
            lines.append('%-28s %10d  %s' % ('firmware/%s/%s' % (v, d), os.path.getsize(p), sha256(p)))
    lines.append('')
    lines.append('整片烧录: esptool --chip esp32p4 -p COMx -b 460800 write_flash 0x0 firmware/<rev3|legacy>/merged.bin')
    lines.append('应用更新: esptool --chip esp32p4 -p COMx -b 460800 write_flash 0x10000 firmware/<rev3|legacy>/app.bin')
    lines.append('或网页 系统 -> 固件更新 上传 app.bin (OTA)')
    lines.append('')
    lines.append('访问: ETH-M 板 → 串口打印 [ETH] DHCP IP（无 DHCP 15 秒后落 192.168.77.1/30）；')
    lines.append('      Wi-Fi 板 → 连热点 P4-CAN-xxxx（默认 192.168.4.1），与参考版一致；')
    lines.append('      开机串口 [BOARD] type=... 会打印识别到的板型与途径（phy-probe/hosted-probe/nvs-cache/nvs-force）')
    open(os.path.join(REL_DIR, '固件信息.txt'), 'w', encoding='utf-8', newline='').write('\r\n'.join(lines) + '\r\n')

    # 一键刷机.bat（交互输入 COM 口与芯片版本）
    bat = [
        '@echo off',
        'chcp 65001 >nul',
        'setlocal',
        'cd /d "%~dp0"',
        'set /p PORT=请输入串口号（例如 COM5）: ',
        'set /p VER=芯片版本 1=rev3(post-v3 新板) 2=legacy(prev3 旧板) [默认1]: ',
        'if "%VER%"=="2" (set V=legacy) else (set V=rev3)',
        'if "%PORT%"=="" (echo 未输入串口号 & pause & exit /b 1)',
        'tools\\esptool.exe --chip esp32p4 -p %PORT% -b 460800 write_flash 0x0 firmware\\%V%\\merged.bin',
        'if errorlevel 1 (echo 烧录失败 & pause & exit /b 1)',
        'echo 烧录完成。重启后看串口 [BOARD] 板型、[ETH] DHCP IP（Wi-Fi 板连热点 192.168.4.1）',
        'pause',
    ]
    open(os.path.join(REL_DIR, '一键刷机.bat'), 'w', encoding='utf-8', newline='').write('\r\n'.join(bat) + '\r\n')

    # SHA256SUMS.txt
    sums = []
    for base, _, files in os.walk(REL_DIR):
        for fn in sorted(files):
            if fn == 'SHA256SUMS.txt':
                continue
            p = os.path.join(base, fn)
            rel = os.path.relpath(p, REL_DIR).replace('\\', '/')
            sums.append('%s  %s' % (sha256(p), rel))
    open(os.path.join(REL_DIR, 'SHA256SUMS.txt'), 'w', encoding='utf-8', newline='\n').write('\n'.join(sums) + '\n')

    # zip
    with zipfile.ZipFile(ZIP_PATH, 'x', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for base, _, files in os.walk(REL_DIR):
            for fn in files:
                p = os.path.join(base, fn)
                z.write(p, os.path.join(PKG_NAME, os.path.relpath(p, REL_DIR)))
    with zipfile.ZipFile(ZIP_PATH, 'r') as z:
        for line in sums:
            digest, rel = line.split('  ', 1)
            if hashlib.sha256(z.read(PKG_NAME + '/' + rel)).hexdigest() != digest:
                raise ValueError('ZIP verification failed: ' + rel)
    print('release dir :', REL_DIR)
    print('release zip :', ZIP_PATH, os.path.getsize(ZIP_PATH), 'bytes')
    print('zip sha256  :', sha256(ZIP_PATH))
    return 0


if __name__ == '__main__':
    sys.exit(main())
