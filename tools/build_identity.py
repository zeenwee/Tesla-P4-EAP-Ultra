"""Create one hardware-independent build stamp. Reject stale, mixed and mismatched binaries."""
from __future__ import annotations

import argparse
from datetime import datetime, timedelta, timezone
import gzip
from hashlib import sha256
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
SKETCH = ROOT / 'P4-CAN-Universal-v3.29.3'
VARIANTS = ('rev3', 'legacy')
# rev3-c5：同一份源码 + C5 ESP-Hosted 补丁对象（ESP32-P4-WIFI6-DB 等 C5 板），单独成对检查不参与 rev3/legacy 配对。
REVISION_BY_VARIANT = {'rev3': 'postv3', 'legacy': 'prev3', 'rev3-c5': 'postv3'}
# 2026-12-27：C6 无线板（rev3 / legacy，原厂 stock ESP-Hosted）只有 16MB Flash → FlashSize=16M + app3M_fat9M_16MB；
# rev3-c5（ETH-M 32MB / WIFI6-DB C5 32MB）仍是 FlashSize=32M + app5M_fat24M_32MB。
FLASH_BYTES_BY_VARIANT = {'rev3': 16 * 1024**2, 'legacy': 16 * 1024**2, 'rev3-c5': 32 * 1024**2}
PARTITION_BY_VARIANT = {'rev3': 'app3M_fat9M_16MB', 'legacy': 'app3M_fat9M_16MB', 'rev3-c5': 'app5M_fat24M_32MB'}
VALID_VARIANTS = tuple(REVISION_BY_VARIANT)
BUILD = ROOT / 'build' / 'local'
STAMP = re.compile(r'B(\d{8}_\d{6}_\d{3})_([0-9a-f]{12})')
CN = timezone(timedelta(hours=8))


def require(condition, message):
    if not condition:
        raise ValueError(message)


def firmware_name():
    ino = (SKETCH / (SKETCH.name + '.ino')).read_text(encoding='utf-8')
    return re.search(r'^#define FW_VERSION "([A-Za-z0-9.\-]+)"', ino, re.M).group(1)


def source_hash():
    # Only compilation inputs. Tests, previous builds and archives are not compiled.
    h = sha256()
    files = [ROOT / 'build.ps1', SKETCH / 'tools' / 'build_dashboard.py']
    patch_script = ROOT / 'tools' / 'patch_c5_hosted.py'
    if patch_script.is_file():
        files.append(patch_script)
    files += [p for p in SKETCH.rglob('*') if p.is_file() and
              p.suffix.lower() in {'.h', '.hpp', '.c', '.cpp', '.ino', '.s', '.html'} and
              not set(p.relative_to(SKETCH).parts[:-1]) & {'tests', 'build', 'tools'} and
              p.relative_to(SKETCH).as_posix() != 'src/build_stamp.c']
    for p in sorted(files):
        h.update(p.relative_to(ROOT).as_posix().encode('utf-8') + b'\0')
        h.update(sha256(p.read_bytes()).digest())
    return h.hexdigest()


def new_stamp():
    return 'B' + datetime.now(CN).strftime('%Y%m%d_%H%M%S_%f')[:19] + '_' + source_hash()[:12]


def check_image(variant, stamp, fqbn):
    match = STAMP.fullmatch(stamp)
    require(match is not None, 'invalid build stamp')
    timestamp, digest = match.groups()
    require(variant in REVISION_BY_VARIANT, 'invalid variant: ' + variant)
    revision = REVISION_BY_VARIANT[variant]
    require('ChipVariant=' + revision + ',' in fqbn, 'wrong FQBN for ' + variant)
    flash_mb = FLASH_BYTES_BY_VARIANT[variant] // (1024**2)
    require('FlashSize=%dM,' % flash_mb in fqbn, 'wrong FlashSize in FQBN for ' + variant)
    require('PartitionScheme=' + PARTITION_BY_VARIANT[variant] + ',' in fqbn, 'wrong PartitionScheme in FQBN for ' + variant)
    source = source_hash()
    require(source.startswith(digest), 'source changed during/after build; rebuild both variants')
    base = BUILD / variant / (SKETCH.name + '.ino')
    image = Path(str(base) + '.bin').read_bytes()
    elf_hash = sha256(Path(str(base) + '.elf').read_bytes()).hexdigest()
    merged = Path(str(base) + '.merged.bin').read_bytes()
    require(len(merged) == FLASH_BYTES_BY_VARIANT[variant] and merged[0x10000:0x10000 + len(image)] == image, 'different app in merged image')
    require(image[:1] == b'\xe9' and image[32:36] == bytes.fromhex('3254cdab'), 'invalid ESP app descriptor')
    # First segment starts after the 24-byte ESP image header and 8-byte segment header.
    require(image[32+144:32+176].hex() == elf_hash, 'ELF/app hash mismatch')
    version = firmware_name()
    build_id = stamp + '-' + variant
    require(build_id.encode() in image and version.encode() in image, 'wrong embedded build identity')
    html = (SKETCH / 'dashboard_source.html').read_bytes()
    ui_hash = sha256(html).hexdigest()
    header = (SKETCH / 'index_html.h').read_text(encoding='utf-8')
    packed = bytes.fromhex(''.join(re.findall(r'0x([0-9a-fA-F]{2})', header)))
    require(packed in image and gzip.decompress(packed) == html and ui_hash.encode() in image, 'dashboard is stale')
    started = datetime.strptime(timestamp, '%Y%m%d_%H%M%S_%f').replace(tzinfo=CN)
    return dict(fwVersion=version, stamp=stamp, buildId=build_id, startedAt=started.isoformat(timespec='milliseconds'),
                buildVariant=variant, fqbn=fqbn, sourceSha256=source, uiSha256=ui_hash, elfSha256=elf_hash,
                appSha256=sha256(image).hexdigest(), appBytes=len(image), mergedSha256=sha256(merged).hexdigest(),
                dashboardBytes=len(packed))


def checked_pair():
    pair = {}
    for v in VARIANTS:
        saved = json.loads((BUILD / v / 'build-info.json').read_text(encoding='utf-8'))
        require(saved == check_image(v, saved['stamp'], saved['fqbn']), 'changed artifact: ' + v)
        pair[v] = saved
    for key in ('stamp', 'sourceSha256', 'uiSha256', 'fwVersion'):
        require(len({r[key] for r in pair.values()}) == 1, 'mixed builds: ' + key)
    require(pair['rev3']['elfSha256'] != pair['legacy']['elfSha256'], 'identical images for different chips')
    return pair


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest='action', required=True)
    sub.add_parser('stamp')
    rec = sub.add_parser('record')
    rec.add_argument('variant', choices=VALID_VARIANTS)
    rec.add_argument('stamp')
    rec.add_argument('fqbn')
    ws = sub.add_parser('write-stamp')
    ws.add_argument('stamp')
    ws.add_argument('variant', choices=VALID_VARIANTS)
    sub.add_parser('check')
    args = parser.parse_args()
    if args.action == 'stamp':
        print(new_stamp())
    elif args.action == 'write-stamp':
        match = STAMP.fullmatch(args.stamp)
        require(match is not None, 'invalid build stamp')
        path = SKETCH / 'src' / 'build_stamp.c'
        content = ('/* Generated by build.ps1 before each build; excluded from source_hash(). */\n'
                   'const char P4_BUILD_ID_VALUE[] = "' + args.stamp + '-' + args.variant + '";\n')
        if not path.is_file() or path.read_text(encoding='utf-8') != content:
            path.write_text(content, encoding='utf-8', newline='\n')
        print(args.stamp + '-' + args.variant)
    elif args.action == 'record':
        info = check_image(args.variant, args.stamp, args.fqbn)
        (BUILD / args.variant / 'build-info.json').write_text(json.dumps(info, indent=2) + '\n', encoding='utf-8', newline='\n')
        print('identity:', info['buildId'], 'ELF:', info['elfSha256'][:16], 'app:', info['appSha256'][:16])
    else:
        print(json.dumps(checked_pair(), indent=2))
