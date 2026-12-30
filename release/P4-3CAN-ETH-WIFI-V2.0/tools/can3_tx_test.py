#!/usr/bin/env python3
"""调用板端 CAN3 发送诊断测试接口并打印前后 CAN 统计（不走代理直连）。

用法：
  python can3_tx_test.py                        # 默认板地址 http://192.168.4.1（Wi-Fi 板热点）
  python can3_tx_test.py http://192.168.77.1    # 指定板地址（如 ETH-M 有线板）
  python can3_tx_test.py "count=1"              # 传额外 query（可选 count/id/dlc/data/gapMs）
"""
import json
import os
import sys
import urllib.error
import urllib.request

BASE = os.environ.get("P4CAN_BASE", "http://192.168.4.1")
OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def get_json(path, timeout=8):
    with OPENER.open(BASE + path, timeout=timeout) as r:
        return json.loads(r.read().decode("utf-8", "replace"))


def post_json(path, timeout=20):
    req = urllib.request.Request(BASE + path, data=b"", method="POST")
    with OPENER.open(req, timeout=timeout) as r:
        return json.loads(r.read().decode("utf-8", "replace"))


def can3(sysstats):
    return {
        k: sysstats.get(k)
        for k in (
            "can3Ready",
            "can3TrafficOnline",
            "can3RxCount",
            "can3TxAccepted",
            "can3TxRejected",
            "can3BusOffCount",
            "can3Recoveries",
            "can3Tec",
            "can3Rec",
        )
    }


def main():
    args = list(sys.argv[1:])
    global BASE
    if args and args[0].startswith("http"):
        BASE = args.pop(0).rstrip("/")
    query = args[0] if args else "count=1"
    print("BASE        :", BASE)
    try:
        st = get_json("/api/system/can3-tx-test")
        print(
            "status before:",
            json.dumps(
                {k: st.get(k) for k in ("can3Ready", "allRunning", "partyTxBlocked", "last")},
                ensure_ascii=False,
            ),
        )
    except Exception as e:
        print("GET status failed:", repr(e))
    before = can3(get_json("/api/system/stats"))
    print("CAN3 before :", json.dumps(before, ensure_ascii=False))
    try:
        res = post_json("/api/system/can3-tx-test?" + query)
        print("TEST RESULT :", json.dumps(res, ensure_ascii=False, indent=2))
    except urllib.error.HTTPError as e:
        body = e.read().decode("utf-8", "replace")
        print("TEST HTTP", e.code, body)
        return 1
    after = can3(get_json("/api/system/stats"))
    print("CAN3 after  :", json.dumps(after, ensure_ascii=False))
    ap = get_json("/api/away-park/stats")
    print(
        "away-park   :",
        json.dumps(
            {
                k: ap.get(k)
                for k in (
                    "party30a",
                    "party30aDegraded",
                    "seat30aAlt",
                    "partyTxBlocked",
                    "partyTxLastId",
                    "partyTxLastDlc",
                    "enabled",
                    "safetyTest",
                )
            },
            ensure_ascii=False,
        ),
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
