# -*- coding: utf-8 -*-
"""P4-3CAN 蓝牙控制命令行（BLE → 固件全部 /api/… 接口，热点/网页不可用时兜底）

用法（需已安装 bleak：pip install bleak）：
  python tools\\ble_api_cli.py --scan
  python tools\\ble_api_cli.py "GET /api/system/build"
  python tools\\ble_api_cli.py "GET /api/wifi/status" "POST /api/nag/update?enabled=1"
  python tools\\ble_api_cli.py --repl          # 交互：逐行输入 GET /api/... 或 POST /api/... [正文]

设备：广播名 JIANG-P4-3can，NUS 服务 6E400001-B5A3-F393-E0A9-E50E24DCCA9E
      RX（写）6E400002-… / TX（通知）6E400003-…
协议：一行 JSON {"id":N,"method":"GET","path":"/api/..."}（可带 "body":"a=b&c=d"）
      设备回一行 JSON {"id":N,"ok":true,"status":200,"body":...}
"""
import argparse
import asyncio
import json
import sys
import time

try:
    from bleak import BleakClient, BleakScanner
except ImportError:  # pragma: no cover
    print("缺少 bleak：请先执行  pip install bleak")
    sys.exit(2)

SVC = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"
NAME = "JIANG-P4-3can"


async def scan(hint=True):
    found = {}

    def det(dev, adv):
        uuids = [str(u).lower() for u in (adv.service_uuids or [])]
        name = dev.name or (adv.local_name or "")
        if name == NAME or SVC in uuids:
            found[dev.address] = (dev, adv.rssi, bool(uuids and SVC in uuids))

    sc = BleakScanner(detection_callback=det)
    await sc.start()
    await asyncio.sleep(5.0)
    await sc.stop()
    res = list(found.values())
    if hint:
        if not res:
            print("未发现设备（确认板子上电、在广播；BLE 可能被手机 App 占用）")
        for dev, rssi, has_svc in res:
            print("  %-20s rssi=%s name=%s nus=%s" % (dev.address, rssi, dev.name, has_svc))
    return res


class BleSession:
    def __init__(self):
        self.cli = None
        self.buf = bytearray()
        self.got = asyncio.Event()
        self.responses = {}
        self.seq = 0

    def _on_notify(self, _c, data):
        self.buf.extend(bytes(data))
        while b"\n" in self.buf:
            idx = self.buf.index(0x0A)
            line = bytes(self.buf[:idx]).decode("utf-8", "replace")
            del self.buf[: idx + 1]
            try:
                obj = json.loads(line)
            except Exception:
                continue
            self.responses[str(obj.get("id"))] = obj
            self.got.set()

    async def connect(self, address=None):
        devs = await scan(hint=False)
        if not devs:
            # 再扫一次（刚上电/刚重启时广播可能晚几秒）
            await asyncio.sleep(3.0)
            devs = await scan(hint=False)
        if not devs:
            raise RuntimeError("未找到 JIANG-P4-3can（蓝牙未广播）")
        if address:
            devs = [d for d in devs if d[0].address.lower() == address.lower()] or devs
        dev = devs[0][0]
        print("连接 %s (%s)…" % (dev.address, dev.name), flush=True)
        self.cli = BleakClient(dev, pair=True, timeout=30.0)
        await self.cli.connect()
        await self.cli.start_notify(TX, self._on_notify)
        print("已连接 mtu=%s" % getattr(self.cli, "mtu_size", "?"), flush=True)

    async def call(self, method, path, body=None, timeout=40.0):
        self.seq += 1
        rid = self.seq
        payload = {"id": rid, "method": method.upper(), "path": path}
        if body:
            payload["body"] = body
        line = (json.dumps(payload, ensure_ascii=False) + "\n").encode("utf-8")
        for off in range(0, len(line), 20):
            await self.cli.write_gatt_char(RX, line[off:off + 20], response=True)
        t0 = time.time()
        while time.time() - t0 < timeout:
            obj = self.responses.pop(str(rid), None)
            if obj is not None:
                return obj
            self.got.clear()
            try:
                await asyncio.wait_for(self.got.wait(), timeout=min(1.0, timeout))
            except asyncio.TimeoutError:
                pass
        raise TimeoutError("%s %s 无响应（%.0fs）" % (method, path, timeout))

    async def close(self):
        if self.cli:
            try:
                await self.cli.disconnect()
            except Exception:
                pass


def parse_command(text):
    parts = text.strip().split(None, 2)
    if len(parts) < 2:
        raise ValueError("格式：GET /api/... 或 POST /api/... [正文]")
    method, path = parts[0].upper(), parts[1]
    body = parts[2] if len(parts) > 2 else None
    return method, path, body


def show(obj):
    print(json.dumps(obj, ensure_ascii=False, indent=2), flush=True)


async def main():
    ap = argparse.ArgumentParser(description="P4-3CAN BLE API CLI")
    ap.add_argument("--scan", action="store_true", help="只扫描广播设备")
    ap.add_argument("--address", default="", help="指定 BLE 地址（Windows 为 MAC，如 AA:BB:..）")
    ap.add_argument("--repl", action="store_true", help="交互模式")
    ap.add_argument("cmds", nargs="*", help='"GET /api/system/build" 等')
    args = ap.parse_args()

    if args.scan:
        await scan()
        return 0
    sess = BleSession()
    await sess.connect(args.address or None)
    try:
        if args.repl:
            print("输入 GET /api/... 或 POST /api/... [正文]，空行退出", flush=True)
            while True:
                line = await asyncio.to_thread(sys.stdin.readline)
                if not line:
                    break
                line = line.strip()
                if not line:
                    break
                try:
                    m, p, b = parse_command(line)
                    show(await sess.call(m, p, b))
                except Exception as e:
                    print("ERR:", e, flush=True)
        for c in args.cmds:
            m, p, b = parse_command(c)
            show(await sess.call(m, p, b))
    finally:
        await sess.close()
    return 0


if __name__ == "__main__":
    try:
        sys.exit(asyncio.run(main()))
    except Exception as exc:  # noqa
        print("ERR:", exc)
        sys.exit(1)
