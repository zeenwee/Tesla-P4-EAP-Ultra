# -*- coding: utf-8 -*-
"""Build a single-file offline preview of the P4CAN-PureEdition ETH dashboard.

Reads  P4-CAN-Universal-v3.29.3/dashboard_source.html (the same page baked into index_html.h)
Writes preview/ui-preview.html  (mock /api/* responses injected; double-click to open)

The mock mirrors the ETH firmware behaviour where it matters:
  * /api/wifi/status  -> returns the Ethernet status (ssid "以太网", ip ...)
  * Wi-Fi writes      -> 409 "Wi-Fi 已禁用 · 本固件走以太网"
  * /api/s3xy/stats   -> btLocked:true
  * S3XY writes       -> 409 "蓝牙已禁用 · 本固件不启用蓝牙"
Other GET endpoints return plausible driving data; POST toggles update the mock state so
switches stay where you put them.
"""
import hashlib, json, os, sys
from pathlib import Path

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'P4-CAN-Universal-v3.29.3', 'dashboard_source.html')
OUT_DIR = os.path.join(ROOT, 'preview')
OUT = os.path.join(OUT_DIR, 'ui-preview.html')

ALLOWED_PINS = [p for p in range(55) if p not in (24, 25, 31, 51, 52)]
PINS = {"tx": [2, 3, 4], "rx": [20, 21, 22]}

CAN_STATUS = {
    "canBusCount": 3,
    "can1Name": "BODY", "can1TxPin": 2, "can1RxPin": 20, "can1State": 0,
    "can1RxCount": 128340, "can1TrafficAgeMs": 45, "can1TxAccepted": 1520, "can1TxRejected": 0,
    "can1BusOffCount": 0, "can1RxMissed": 0, "can1RxOverrun": 0,
    "can1Ready": True, "can1TrafficSeen": True, "can1TrafficOnline": True,
    "can2Name": "CHASSIS", "can2TxPin": 3, "can2RxPin": 21, "can2State": 0,
    "can2RxCount": 96420, "can2TrafficAgeMs": 38, "can2TxAccepted": 642, "can2TxRejected": 0,
    "can2BusOffCount": 0, "can2RxMissed": 0, "can2RxOverrun": 0,
    "can2Ready": True, "can2TrafficSeen": True, "can2TrafficOnline": True,
    "can3Name": "PARTY", "can3TxPin": 4, "can3RxPin": 22, "can3State": 0,
    "can3RxCount": 18760, "can3TrafficAgeMs": 52, "can3TxAccepted": 210, "can3TxRejected": 0,
    "can3BusOffCount": 0, "can3RxMissed": 0, "can3RxOverrun": 0,
    "can3Ready": True, "can3TrafficSeen": True, "can3TrafficOnline": True,
}

CAPS = {
    "nagSupported": True, "nagTorqueSupported": True, "nagTsl9Supported": True,
    "advancedEapSupported": True, "pedalMapSupported": True,
    "apDriveProfileSupported": True, "apDriveProfile": False,
    "apDriveProfileRegenRaw": 0, "apDriveProfileRegenName": "标准",
    "bodyControlsSupported": True, "euUnlockSupported": True,
}

MOCK = {}

# ── profile / features ────────────────────────────────────────────────
_profile = dict(CAN_STATUS)
_profile.update(CAPS)
_profile.update({
    "ok": True, "setupMode": False, "nvsError": False, "migrationNotice": False,
    "profile": 3, "profileName": "Model Y Legacy", "topology": 2, "topologyName": "三路 CAN",
    "canA": "车身", "canB": "底盘", "canExtra": "PARTY",
    "routeABus": 1, "routeBBus": 2, "turn": 2, "turnName": "拨杆",
    "tlsscRestoreSupported": True, "bannedSupported": True,
})
MOCK["/api/profile/status"] = _profile

_features = dict(CAPS)
_features.update({
    "ok": True, "lab": True, "doorCancel": False,
    "banned": True, "tlsscRestore": True,
    "tlsscRestoreSupported": True, "bannedSupported": True, "s3xy": False,
})
MOCK["/api/features/status"] = _features

# ── snapshot (home-fast & slow) ───────────────────────────────────────
_cantraffic = dict(CAN_STATUS)
_cantraffic.update({
    "nativeATrafficSeen": True, "nativeATrafficOnline": True, "nativeATrafficAgeMs": 45,
    "twaiTrafficSeen": True, "twaiTrafficOnline": True, "twaiTrafficAgeMs": 38,
})
MOCK["/api/snapshot"] = {
    "fast": {
        "nag": {"torque": 1.62, "handsOnState": 0, "stoppedGate": False,
                "stopCarrierActive": False, "apActive": True, "canAState": 0},
        "blink": {"enabled": True, "noaActive": True, "noaSessionState": 2,
                  "noaSessionStateName": "READY", "noaStabilizationRemainingMs": 0,
                  "noaExitRemainingMs": 0, "cancelPaused": False, "dasStateValid": True,
                  "dasState": 3, "displayStateValid": True, "displayState": 2,
                  "canReinitializing": False},
        "summon": {"canState": 0, "canStateName": "RUNNING"},
        "cantraffic": _cantraffic,
        "tempCenti": 4680,
        "uptimeSec": 3725,
        "r79": {"txState": "INJECTING", "apWaitRemainingMs": 0, "apGateReason": "-",
                "txReason": "AP_ACTIVE", "gearName": "D", "dasState": 3,
                "dasStateValid": True, "txOk": 5120, "txFail": 0,
                "lastTxValid": True, "lastTxAgeMs": 28},
        "safety": {"speedCentiKph": 6830, "speedValid": True},
    },
    "slow": {
        "blink": {"enabled": True, "delayMs": 350},
        "summon": {"tlssc": True},
        "s3xy": {"bluetoothEnabled": False, "pairedCount": 0, "connectedCount": 0},
        "r79": {"smartMode": 1},
        "lab3f8": {"alcMode": 0},
    },
}

# ── BMS ───────────────────────────────────────────────────────────────
MOCK["/api/bms/status"] = {
    "ok": True, "online": True, "seen": True, "ageMs": 820, "frames": 4210,
    "busMask": 2, "lastBus": 1,
    "has132": True, "has292": True, "has332": True, "has33A": True,
    "has312": True, "has212": False, "has352": False,
    "packV": 371.2, "packA": 12.4, "powerKw": 4.6, "timeToFullH": 0.0,
    "socUI": 68.5, "socMin": 68.0, "socMax": 69.0, "socAvg": 68.4,
    "rangeKm": 342.0, "idealRangeKm": 356.0, "whKm": 152.0,
    "actualSoc": 68, "usableSoc": 69,
    "cellVMax": 3.712, "cellVMin": 3.698, "cellMaxIdx": 12, "cellMinIdx": 71,
    "packTMax": 28.5, "packTMin": 26.0, "thermistorTMax": 29.0,
    "thermistorTMin": 25.5, "minPackT": 26.0,
    "fullPackKwh": 71.4, "remainingKwh": 49.2,
    "initialFullPackKwh": 0.0, "initialFullPackBmsKwh": 74.0,
    "initialFullPackManualKwh": 74.0, "sohPct": 96.5,
    "fullPackValid": True, "initialFullPackValid": True, "capacityValid": True,
    "initialFullPackBmsValid": True, "initialFullPackManualValid": True,
    "initialFullPackSource": "manual",
}

# ── EAP no-restart ────────────────────────────────────────────────────
MOCK["/api/eap-norestart/stats"] = {
    "enabled": True, "prereq": True, "banned": True, "restore": True,
    "parkIdle": False, "stockFresh": True, "cacheValid": True,
    "frameLimit": 40, "windowLimitMs": 120000, "windowLeftMs": 0,
    "cacheHex": "55AA0C0000000000", "stockRx": 128,
    "bootOk": 10, "bootFail": 0, "bootPrimeDone": True,
    "replayOk": 10, "replayFail": 0, "replayBusy": 0, "replaySkip": 0,
    "burst": 0, "lastErrName": "NONE",
}

# ── summon / TLSSC ────────────────────────────────────────────────────
MOCK["/api/summon/stats"] = {
    "ok": True, "monitoring": True, "tlssc": True,
    "tlsscHighwayGateEnabled": True, "tlsscBlockInNoa": False,
    "tlsscInjectedActive": False, "tlsscClearPending": False,
    "tlsscClearTxOk": 0, "tlsscClearTxFail": 0,
    "roadContextValid": True, "roadContextFresh": True, "roadContextAgeMs": 420,
    "roadClass": 1, "gpsRoadMatch": True, "navRouteActive": True, "controlledAccess": False,
    "apActive": True, "parked": False, "summoning": False,
    "txOk": 120, "txFail": 0, "rx280": 154, "rx390": 154, "rx921": 40, "rx1016": 0,
}

# ── auto blinker (lane change) ────────────────────────────────────────
MOCK["/api/blinkA/stats"] = {
    "ok": True, "enabled": True, "fullDetent": False, "fullDetentSupported": True,
    "apActive": True, "noaActive": True, "noaRawActive": True,
    "noaStabilizationSeconds": 3, "noaStabilized": True,
    "noaStabilizationRemainingMs": 0, "noaExitRemainingMs": 0,
    "cancelPaused": False, "cancelPauseRemainingMs": 0, "cancelPauseSeconds": 5,
    "delayMs": 350, "armed": False, "pendingDir": 0, "remainMs": 0,
    "txOk": 12, "txFail": 0, "txRequests": 14, "txBlocked": 2,
}

# ── NAG ───────────────────────────────────────────────────────────────
MOCK["/api/nag/config"] = {
    "enabled": True, "ignoreApState": False, "method": 1, "methodName": "TSL9",
    "tsl9Sequence": 0, "tsl9SequenceName": "PLUS_MINUS",
    "tsl9Window": 0, "tsl9WindowName": "3s",
    "tsl9InputMode": 0, "tsl9Direction": 0, "tsl9DirectionName": "PLUS_FIRST",
    "torqueRightScrollEnabled": False, "torqueRightScrollIntervalSeconds": 5,
    "torqueRightScrollPattern": 0, "tsl9RightPeriodicEnabled": False,
    "tsl9RightPeriodicIntervalSeconds": 5,
    "tsl9LegacyRoute": 0, "tsl9LegacyRouteSelectable": False, "tsl9EffectiveRoute": "CHASSIS_0x399",
    "pauseAtZeroSpeed": True, "modeHStopBehavior": 0, "modeHStopBehaviorName": "STOCK_CARRIER",
    "mode": 7, "targetId": 880, "hoRatePct": 30, "burstMs": 700, "pauseMs": 300,
    "apStateId": 0, "steeringId": 0, "humanVariant": 0, "humanVariantCode": "H0",
    "humanVariantLabel": "标准", "humanPreset": "HUMAN_INTERACTION_OPPOSITE_CARRIER",
    "humanPeakMinNm": 1.50, "humanPeakMaxNm": 1.80, "hoPolicy": 0,
    "hoPolicyName": "STOCK", "ho1ThresholdNm": 0.50, "ho2ThresholdNm": 1.00,
    "visualRescueEnabled": False, "visualRescueDelayMs": 0,
    "torque": [{"b2": 0x0C, "b3": 0x8A, "nm": 1.62}],
}
MOCK["/api/nag/stats"] = {
    "method": 1, "methodName": "TSL9",
    "tsl9Rx": 512, "tsl9Modified": 30, "tsl9HandsOnModified": 4,
    "tsl9TxOk": 30, "tsl9TxFail": 0,
    "rx": 128340, "echo": 512, "txOk": 30, "txFail": 0,
    "nativeATxOkTotal": 1520, "nativeATxFailTotal": 0, "latUs": 240,
    "ho": 0, "torque": 1.62, "uptimeS": 3725,
    "apState": 4, "dasState": 3, "dasStateValid": True, "handsOnState": 0,
    "steeringDeg": 1.5, "vehicleSpeedKph": 68.30, "vehicleSpeedValid": True,
    "vehicleSpeedFresh": True, "vehicleSpeedAgeMs": 45,
    "pauseAtZeroSpeed": True, "stoppedGate": False, "humanMode": True,
    "humanVariant": 0, "humanVariantCode": "H0", "humanVariantLabel": "标准",
    "humanPhase": "RUNNING", "humanOutputNm": 1.62, "humanPaused": False,
    "apActive": True, "lastTxAgeMs": 160, "maxTxGapMs": 4120,
    "sessionAgeMs": 185000, "sessionTxOk": 30,
    "skipDisabled": 0, "skipBootDelay": 0, "skipWarmup": 0, "skipSelfFrame": 0,
    "skipHandsOn": 0, "skipApInvalid": 0, "skipApInactive": 0, "skipDecision": 0,
    "skipStopped": 0, "skipSpeedStale": 0,
    "blockMutex": 0, "blockNativeANotReady": 0, "blockEpoch": 0,
    "blockFreshMask": 0, "blockInvalidMsg": 0, "sendError": 0,
    "lastSkip": "AP 未激活", "lastSkipAgeMs": 12500,
    "lastTxBlock": "未阻止", "lastTxBlockAgeMs": 999999,
}

# ── ULC ───────────────────────────────────────────────────────────────
MOCK["/api/ulc/stats"] = {
    "ok": True, "stalkConfirmEnabled": True, "stalkConfirmSupported": True,
    "snoozePending": False, "snoozeAccepted": 0, "snoozeBlocked": 0,
}

# ── driver monitoring ─────────────────────────────────────────────────
MOCK["/api/driver-monitoring/config"] = {
    "ok": True, "enabled": False, "supported": True, "active": False,
    "delaySec": 0, "delayMaxSec": 30,
}

# ── ISA suppression ───────────────────────────────────────────────────
MOCK["/api/isa-suppression/config"] = {
    "ok": True, "enabled": False, "supported": True, "active": False,
    "route": "CHASSIS_0x399", "modified": 0, "txOk": 0, "txFail": 0,
}

# ── summon range unlock ───────────────────────────────────────────────
MOCK["/api/summon-range-unlock/config"] = {
    "ok": True, "enabled": False, "supported": True,
    "coordFresh": True, "phoneFresh": True, "active": False,
    "carCoordRx": 120, "phoneRx": 64, "modified": 0, "skipped": 0,
    "txOk": 0, "txFail": 0, "carCoordAgeMs": 300, "lastHbAgeMs": 200,
}

# ── vision speed control ──────────────────────────────────────────────
MOCK["/api/vision-control/stats"] = {
    "ok": True, "requestDisabled": False, "supported": True, "bus": 1,
    "stateName": "OFF", "modified": 0, "txOk": 0, "txFail": 0,
}

# ── lighting ──────────────────────────────────────────────────────────
MOCK["/api/lighting/stats"] = {
    "ok": True, "apForcedHighBeam": False, "highBeamStrobe": True,
    "hornFlash": True, "hornRunning": False, "rearFogStrobe": True,
    "lowBeamFollow": True, "pilotMode": 1, "rearFogLampOn": False,
    "dynamicBrakeMode": 1, "running": False, "apActive": True,
    "stalkSupported": True, "hsSource": 0, "hsHalfMs": 70,
    "pulseStalkless": False, "strobeRunning": False, "apRunning": False,
    "fogRunning": False, "fogEdge": 0, "rearFogLampStatus": 0,
    "rearFogLampFresh": False, "owner": 0, "ownerName": "NONE",
    "txOk": 0, "txFail": 0,
}

# ── FSD hide / rewrite grade ──────────────────────────────────────────
MOCK["/api/fsd-hide/stats"] = {
    "enabled": False, "rewriteGrade": True, "grade": 3, "gradeRaw": 27,
    "targetTier": 3, "rxA": 0, "rxB": 512, "txA": 0, "txB": 512,
    "skipSummon": 0, "skipContext": 0, "skipQueue": 0, "skipThrottle": 0,
    "txFail": 0, "lastTier": 3, "lastAgeMs": 420, "cooldownRemainingMs": 0,
}

# ── SmartShift (auto gear shift) ──────────────────────────────────────
MOCK["/api/smartshift/stats"] = {
    "ok": True, "enabled": True, "suspended": False, "topologySupported": True,
    "isYl": False, "nvsError": False, "revision": 12,
    "protocolMode": 0, "activeProtocol": 1, "detectedHardwareGen": 13,
    "gearAutomationEnabled": True, "gearSeatbeltSafetyEnabled": True,
    "gearBrakeSafetyBypassEnabled": False, "gearShiftLimit": 1,
    "gearAutoShiftMaxSpeedKph": 8, "gearCooldownMs": 1500,
    "gearBrakeToggleEnabled": True, "gearParkSteeringEnabled": True,
    "gearParkSteeringThresholdDeciDeg": 300, "gearDriveReverseSteeringThresholdDeciDeg": 300,
    "gearScrollEnabled": True, "gearScrollBrakeAuthorizationEnabled": True,
    "gearLeftPositiveAction": 1, "gearLeftNegativeAction": 0,
    "gearRightPositiveAction": 0, "gearRightNegativeAction": 1,
    "bleObstacleFeatureEnabled": True, "bleObstacleSteeringConfirmEnabled": False,
    "bleObstacleSteeringThresholdDeciDeg": 300,
    "gearUssDistancePreset": 0, "gearUssSdiBlockMax": 50, "gearUssSdiCautionMax": 90,
    "gearUssMinValidSdi": 5, "gearUssRadarBlockMaxRaw": 60,
    "currentGear": 4, "currentGearText": "D", "gearValid": True, "gearFresh": True,
    "gearAgeMs": 28,
    "gearTemplate678AgeMs": 40, "gearTemplate678Ready": True,
    "gearValid678Count": 502, "gearTx678Count": 2, "gearEcho678Suppressed": 0,
    "gearTemplate678Seen": 512, "gearTemplate678Rejected": 10,
    "gearTemplate678RejectDlc": 0, "gearTemplate678RejectHex": "", "gearTemplate678Bus": 2,
    "gearTemplate229AgeMs": 60, "gearTemplate229Ready": True,
    "gearValid229Count": 490, "gearTx229Count": 0, "gearEcho229Suppressed": 0,
    "gearTemplate229Seen": 500, "gearTemplate229Rejected": 10, "gearTemplate229Bus": 1,
    "gearBrake145Seen": 120, "gearBrake145Rejected": 0,
    "gearBrake145Hex": "00 00 04 00 00 00 00 00",
    "gearBelt30aRawSeen": 98, "gearBelt30aChecksumFailed": 0,
    "gearBelt30aHex": "C8 00 00 00 00 00 00 00",
    "gearBrakePhysical": False, "gearBrakeSystem": False, "gearBrakeConfirmFrames": 0,
    "gearShiftCountInBrake": 1,
    "driverSeatOccupancyRaw": 1, "driverSeatBuckleRaw": 1,
    "driverSeatbeltConfirmed": True, "driverSeatbeltFallback3A1": False,
    "gearActualSpeedCx100": 6830, "gearSpeedGateOpen": False, "gearSpeedGateConfirmFrames": 0,
    "gearScrollBrakeAuthorized": False, "gearScrollBrakeUsed": 0,
    "gearSteeringConflict": False, "gearSteeringValid": True,
    "gearSteeringAngleDeciDeg": 0, "gearSteeringBaselineValid": False,
    "gearSteeringBaselineDeciDeg": 0, "gearSteeringDeltaDeciDeg": 0,
    "gearSteeringArmed": False, "gearSteeringAckPending": False,
    "gearCooldownActive": False, "gearCooldownRemainingMs": 0,
    "gearLastEvent": 0, "gearLastAction": 0, "gearLastBlockReason": 0,
    "gearSuccessCount": 1, "gearFailureCount": 0,
    "bleObstacleTarget": 0, "bleObstacleTriggerState": 0, "bleObstacleTriggerReject": 0,
    "partyObstacleSourceReady": True, "partyObstaclePairFresh": True,
    "partyObstacleSuggestedGear": 0, "partyObstacleTorqueDirection": 0,
    "v12FaultActive": False, "v12FrontState": 1, "v12RearState": 1,
    "v12RadarValid": True, "v12RadarBlocked": False, "v12RadarRaw": 120,
    "v12FrontValidCount": 3, "v12FrontMinRaw": 100,
    "v12RearValidCount": 3, "v12RearMinRaw": 110,
}

# ── system / network (ETH firmware behaviour) ─────────────────────────
MOCK["/api/system/stats"] = {
    "fwVersion": "P4-3CAN-ETH-V1.1", "boardType": "ETH-M(IP101)",
    "buildId": "PREVIEW-rev3", "buildVariant": "rev3", "chipRevision": 302,
    "compiledAt": "预览 · 非实机", "elfSha256": "", "uiSha256": "",
    "lowPowerMode": False, "cpuMhz": 400,
    "powerStage": "wifi_disabled",
    "networkState": "READY",
    "ethIp": "192.168.1.50", "ethMask": "255.255.255.0", "ethGw": "192.168.1.1",
    "boardCode": 1, "ethLinkUp": True, "ethFallback": False,
    "ethLinkMbps": 100, "ethMac": "02:00:00:00:77:01", "ethLinkDrops": 0,
    "hostedHostVersion": "", "hostedC6Version": "",
    "freeHeap": 182400, "minFreeHeap": 168000, "largestHeapBlock": 110000,
    "stackCanA": 2100, "stackCanB": 2048, "stackCanSup": 2800,
    "stackWeb": 3600, "stackS3xy": 0,
    "s3xyDiagnosticsEnabled": False, "s3xyLogCapacity": 0,
    "uptimeS": 3725, "nativeAReady": True, "nativeAState": 0, "twaiReady": True,
    "nativeATxOk": 1520, "nativeATxFail": 0,
    "resetReason": "POWERON", "brownoutCount": 0, "bootCount": 42,
}
MOCK["/api/wifi/status"] = {
    "ok": True, "ssid": "以太网", "passwordIsDefault": True,
    "ip": "192.168.1.50", "altIp": False, "networkState": "READY",
    "hostedWifiStarted": False, "bleStartupAllowed": False,
    "portal": False, "portalActive": False,
}
MOCK["/api/wifi/uplink"] = {
    "ok": True,
    "uplink": {"enabled": False, "haveCfg": False, "ssid": "", "connected": False,
               "napt": False, "ip": "", "rssi": 0, "attempts": 0, "upSec": 0,
               "stations": 0, "error": "wifi-disabled"},
}
MOCK["/api/wifi/filter"] = {
    "ok": True,
    "filter": {"mode": 0, "modeName": "off", "running": False, "dhcpSelf": False,
               "queries": 0, "blocked": 0, "probe": False, "probeHits": 0,
               "portal": False, "portalActive": False,
               "blackCount": 0, "whiteCount": 0, "black": "", "white": ""},
}
MOCK["/api/system/board"] = {
    "ok": True, "board": "ETH-M(IP101)", "boardCode": 1, "cached": 1, "force": 0,
}
MOCK["/api/s3xy/stats"] = {
    "ok": True, "bluetoothEnabled": False, "btLocked": True,
    "pairedCount": 0, "connectedCount": 0, "scanning": False,
    "bleInitialized": False, "bleInitFailed": False, "autoEnabled": False,
    "devices": [], "scanResults": [],
}
MOCK["/api/ota/status"] = {
    "ok": True, "inProgress": False, "error": "", "stage": "idle",
    "updateError": 0, "attempt": 0, "receivedBytes": 0, "totalBytes": 0,
}
MOCK["/api/system/can-gpio"] = {
    "ok": True, "valid": True,
    "active": PINS, "saved": PINS, "defaults": PINS,
    "allowedPins": ALLOWED_PINS, "rebootRequired": False, "error": "",
    "scan": {"state": "idle", "progress": 0, "step": "", "hits": [],
             "suggested": None, "ageMs": 0},
}
MOCK["/api/researchcapture/stats"] = {
    "ok": True, "capturing": False, "state": "IDLE", "samples": 0,
    "capacity": 16384, "knownIds": 0, "captureMode": "-",
}

# ── away park (离车泊入) ──────────────────────────────────────────────
MOCK["/api/away-park/stats"] = {
    "ok": True, "engine": "current", "engineUpstream": False,
    "supported": True, "enabled": False, "autoAuthorized": False,
    "safetyTest": False, "slotManual": False, "slotOk": False,
    "swcEnabled": False, "swcSource": 1, "swcHits": 0,
    "stepMode": False, "stepIndex": 1, "stepCanNext": True,
    "needRearm": False, "autoResetCount": 0,
    "simRetryPending": 0, "simRetryOk": 0, "simRetryFail": 0, "simRetryDropped": 0,
    "monitorOnly": False, "sampleMs": 0, "exitPermitted": False, "vehicleConfirmed": False,
    "restoreStatus": "none", "restoreAttempts": 0, "restoreAccepted": 0,
    "roundTxAccepted": 0, "roundTxFailed": 0, "roundLastAccepted": False,
    "roundLastOkAgeMs": 4294967295,
    "triggerCondition": False, "triggerBlocked": False,
    "simulationMask": 0, "simulationActive": False, "simulationInjected": False,
    "rewriting": False, "restoreDone": False,
    "simulation30aValid": True, "simulation3a1Valid": True, "simulation30aDlc": 8,
    "simulationTxOk": 0, "simulationTxFail": 0, "simulationBlocked": 0,
    "simulationLastId": 0, "simulationLastBus": 0,
    "phase": "idle", "state": 0, "ready": False, "parked": False, "waitBrake": False,
    "dasFresh": True, "stockFresh": True, "dasAgeMs": 320, "stockAgeMs": 280,
    "stockBus": 2, "stockReq": 0, "slotFresh": False, "slotType": 0, "slotBus": 0,
    "slotAgeMs": 0, "slotRx": 0, "activeDirection": 0,
    "request": 0, "remainingMs": 0, "enableRemainMs": 0, "sessionRemainMs": 0,
    "countdownRemainMs": 0, "countdownSec": 20, "countdownMs": 20000, "countdownMinSec": 3, "countdownMaxSec": 60,
    "armRemainMs": 0, "conditionsLostMs": 0,
    "simulationLastTxAgeMs": 0, "simulation3c2Valid": True, "simulation102Valid": True,
    "simulation2e1Valid": True, "simulationTx30a": 0, "simulationTx3a1": 0, "simulationTx3c2": 0,
    "simulationTx102": 0, "simulationTx2e1": 0, "simulationRestoreCount": 0,
    "door102Fresh": True, "door2e1Fresh": True, "doorAllClosed": True,
    "doorAnyOpen": False, "doorOpenSeen": False,
    "txOk": 0, "txFail": 0, "lastTxErr": 0, "lastTxErrText": "",
    "txFailStreak": 0, "lastTxAgeMs": 0, "lastTxOkAgeMs": 0,
    "faultCount": 0, "resetCount": 0,
    "dasReadyBit": 24, "dasParkedBit": 25, "dasWaitBrakeBit": 26,
    "beginCount": 0, "abortCount": 0, "session": 0, "reason": 0,
}

MOCK["/api/away-park/das"] = {
    "ok": True, "hasFrame": True, "dlc": 8, "source": 3,
    "sourceName": "0x399(Chassis/B)", "ageMs": 12,
    "readyBit": 24, "parkedBit": 25, "waitBrakeBit": 26,
    "ready": False, "parked": False, "waitBrake": False, "apState": 1,
    "raw": "01 06 DF E0 B0 48 11 6B", "bitsSet": [0, 9, 10, 12, 13, 14, 16, 22, 23, 24, 25, 26, 29, 30, 31, 59, 60, 63],
    "recentFlips": [],
    "slotRaw": "00 00 00 00 00 00 00 00", "slotDlc": 8, "slotAgeMs": 40,
    "slotValidNow": False, "slotTypeParsed": 255,
    "door102Raw": "22 B3 88 04 CE 6C A1 09", "door102AgeMs": 45, "door102Closed": True, "door102Fresh": True,
    "door2e1Raw": "10 21 04 00 12 00 20 08", "door2e1AgeMs": 55, "door2e1Closed": True, "door2e1Fresh": True,
    "sim3c2Valid": True, "sim102Valid": True, "sim2e1Valid": True, "simLastTxAgeMs": 0,
    "simTx30a": 0, "simTx3a1": 0, "simTx3c2": 0, "simTx102": 0, "simTx2e1": 0, "simRestoreCount": 0,
}

# ── POST handlers (keep switches where you put them) ────────────────
_sys = MOCK['/api/system/stats']
_sys['uiSha256'] = hashlib.sha256(Path(SRC).read_bytes()).hexdigest()
_trace = Path(ROOT) / 'build' / 'local' / 'rev3' / 'build-info.json'
if _trace.exists():
    _info = json.loads(_trace.read_text(encoding='utf-8'))
    if _info.get('uiSha256') == _sys['uiSha256']:
        _sys.update({key: _info[key] for key in ('fwVersion','buildId','buildVariant','elfSha256')})
        _sys['compiledAt'] = _info['startedAt'][:19].replace('T', ' ') + ' · 构建开始'
MOCK['/api/system/build'] = {k: _sys[k] for k in ('fwVersion','boardType','buildId','buildVariant','compiledAt','chipRevision','elfSha256','uiSha256','resetReason')}
MOCK['/api/system/events'] = {
    'ok': True, 'capacity': 96, 'total': 3, 'retained': 3, 'dropped': 0,
    'events': [
        {'seq': 1, 'uptimeMs': 120, 'kind': 1, 'code': 1, 'level': 2, 'arg0': 1, 'arg1': 12},
        {'seq': 2, 'uptimeMs': 135, 'kind': 1, 'code': 2, 'level': 1, 'arg0': 1, 'arg1': 0},
        {'seq': 3, 'uptimeMs': 2500, 'kind': 3, 'code': 4, 'level': 1, 'arg0': 0, 'arg1': 1},
    ],
}
MOCK_JS = json.dumps(MOCK, ensure_ascii=False, separators=(',', ':'))

MOCK_SCRIPT = r'''<script>
/* ── 离线预览：模拟设备 /api 响应（仅本预览文件注入，固件页面不含此脚本）── */
(function () {
  'use strict';
  var MOCK = __MOCK_JSON__;
  var M = MOCK;
  window.__P4_PREVIEW__ = true;
  const previewParams = new URLSearchParams(location.search);
  const board = previewParams.get('board') || 'eth';
  const sys = M['/api/system/stats'];
  if (board === 'c5' || board === 'c6') {
    Object.assign(sys,{boardType:'WIFI-'+board.toUpperCase(), boardCode:board==='c5'?3:2,
      hostedC6Version:'2.0.11', networkState:'READY', ethLinkUp:false, ethIp:'', ethMac:'', ethLinkMbps:0});
    Object.assign(M['/api/wifi/status'],{ssid:'P4-CAN',ip:'192.168.4.1',hostedWifiStarted:true,bleStartupAllowed:true});
    Object.assign(M['/api/s3xy/stats'],{btLocked:false});
  } else if (board === 'unknown') {
    Object.assign(sys,{boardType:'UNKNOWN', boardCode:0});
  } else if (board === 'direct') {
    Object.assign(sys,{networkState:'DIRECT', ethIp:'192.168.77.1',ethMask:'255.255.255.252',ethGw:'0.0.0.0',ethFallback:true});
  } else if (board === 'down') {
    Object.assign(sys,{networkState:'LINK_DOWN',ethLinkUp:false,ethLinkMbps:0,ethLinkDrops:1});
  }
  Object.assign(M['/api/system/board'],{board:sys.boardType,boardCode:sys.boardCode,cached:sys.boardCode});
  M['/api/system/build'].boardType = sys.boardType;
  function respond(body, status, headers) {
    var text = (typeof body === 'string') ? body : JSON.stringify(body);
    var st = status || 200;
    return {
      ok: st >= 200 && st < 300,
      status: st,
      headers: { get: function (k) { return (headers && headers[String(k).toLowerCase()]) || null; } },
      text: function () { return Promise.resolve(text); },
      json: function () { return Promise.resolve(JSON.parse(text)); }
    };
  }
  function num(v) { var n = Number(v); return isFinite(n) ? n : v; }
  function bool(v) { return v === '1' || v === 'true' || v === 'on' || v === true; }
  function applyKeys(target, arg, map) {
    for (var k in arg) {
      if (!Object.prototype.hasOwnProperty.call(arg, k)) continue;
      var tk = (map && map[k]) ? map[k] : k;
      if (!(tk in target) && map && map[k] === null) continue;
      target[tk] = num(arg[k]);
    }
  }
  function handlePost(path, arg) {
    var f = M['/api/features/status'];
    if (path === '/api/features/lab') { f.lab = bool(arg.enabled); return respond(f); }
    if (path === '/api/features/door-cancel') { f.doorCancel = bool(arg.enabled); return respond(f); }
    if (path === '/api/features/banned') { f.banned = bool(arg.enabled); return respond(f); }
    if (path === '/api/features/tlssc-restore') { f.tlsscRestore = bool(arg.enabled); return respond(f); }
    if (path === '/api/features/ap-drive-profile') { f.apDriveProfile = bool(arg.enabled); return respond(f); }
    if (path === '/api/features/s3xy') return respond({ok:false, btLocked:true, error:'蓝牙已禁用 · 本固件不启用蓝牙'}, 409);
    if (path === '/api/s3xy/stats') return respond(M['/api/s3xy/stats']);
    if (path.indexOf('/api/s3xy/') === 0) return respond({ok:false, btLocked:true, error:'蓝牙已禁用 · 本固件不启用蓝牙'}, 409);
    if (path === '/api/system/wifi-off' || path === '/api/wifi/apply' || path === '/api/wifi/ap/ip' ||
        path === '/api/wifi/uplink' || path === '/api/wifi/filter' || path === '/api/wifi/filter/probe' ||
        path === '/api/wifi/portal') {
      return respond({ok:false, error:'Wi-Fi 已禁用 · 本固件走以太网'}, 409);
    }
    if (path === '/api/blinkA/enable') { M['/api/blinkA/stats'].enabled = true; return respond({ok:true}); }
    if (path === '/api/blinkA/disable') { M['/api/blinkA/stats'].enabled = false; return respond({ok:true}); }
    if (path === '/api/summon/tlssc-enable') { M['/api/summon/stats'].tlssc = true; return respond({ok:true}); }
    if (path === '/api/summon/tlssc-disable') { M['/api/summon/stats'].tlssc = false; return respond({ok:true}); }
    if (path === '/api/summon/tlssc-highway-gate') { M['/api/summon/stats'].tlsscHighwayGateEnabled = bool(arg.enabled); return respond({ok:true}); }
    if (path === '/api/nag/update') { applyKeys(M['/api/nag/config'], arg); return respond({ok:true}); }
    if (path === '/api/nag/mode') { M['/api/nag/config'].mode = num(arg.m); return respond({ok:true}); }
    if (path === '/api/nag/reset') return respond({ok:true});
    if (path === '/api/ulc/update') { M['/api/ulc/stats'].stalkConfirmEnabled = bool(arg.confirm); return respond({ok:true}); }
    if (path === '/api/driver-monitoring/config') {
      var d = M['/api/driver-monitoring/config'];
      if ('enabled' in arg) d.enabled = bool(arg.enabled);
      if ('delay' in arg) d.delaySec = num(arg.delay);
      return respond(d);
    }
    if (path === '/api/isa-suppression/config') { M['/api/isa-suppression/config'].enabled = bool(arg.enabled); return respond(M['/api/isa-suppression/config']); }
    if (path === '/api/summon-range-unlock/config') { M['/api/summon-range-unlock/config'].enabled = bool(arg.enabled); return respond(M['/api/summon-range-unlock/config']); }
    if (path === '/api/away-park/config') {
      var ap = M['/api/away-park/stats'];
      if ('engine' in arg) {
        ap.engine = num(arg.engine) === 1 ? 'upstream' : 'current';
        ap.engineUpstream = ap.engine === 'upstream';
        ap.enabled = false; ap.autoAuthorized = false; ap.phase = 'idle'; ap.request = 0;
        ap.stepMode = false; ap.safetyTest = false; ap.slotManual = false; ap.slotOk = false;
        ap.rewriting = false; ap.simulationActive = false; ap.restoreDone = true;
        ap.restoreStatus = 'none'; ap.remainingMs = 0; ap.sessionRemainMs = 0;
        ap.armRemainMs = 0; ap.reason = 0; ap.lastTxErr = 0; ap.lastTxErrText = '';
        return respond(ap);
      }
      if ('enabled' in arg) {
        ap.enabled = bool(arg.enabled);
        ap.autoAuthorized = ap.enabled;
        if (ap.enabled) { ap.stepMode = false; ap.needRearm = false; ap.autoResetCount = 0; }
        if (!ap.enabled) { ap.safetyTest = false; ap.stepMode = false; ap.slotManual = false; ap.slotOk = false; }
        if (!ap.enabled && ap.phase !== 'idle') { ap.phase = 'idle'; ap.request = 0; }
        if (ap.engine === 'upstream') {
          ap.rewriting = ap.enabled; ap.simulationActive = ap.enabled;
          ap.simulationMask = ap.enabled ? 7 : 0; ap.restoreDone = true;
          if (ap.enabled) { ap.reason = 0; ap.lastTxErr = 0; ap.lastTxErrText = ''; }
        }
      }
      if (ap.engine === 'upstream' && ('safetyTest' in arg || 'slotConfirm' in arg || 'swcEnabled' in arg || 'swcSource' in arg || 'kick' in arg || 'stepMode' in arg || 'dasReadyBit' in arg || 'dasParkedBit' in arg || 'dasWaitBrakeBit' in arg)) {
        return respond({ok:false, error:'上游基线流程不支持该功能，请切回当前版'}, 409);
      }
      if ('safetyTest' in arg) ap.safetyTest = bool(arg.safetyTest);
      if ('slotConfirm' in arg) { ap.slotManual = bool(arg.slotConfirm); ap.slotOk = ap.slotManual; }
      if ('swcEnabled' in arg) ap.swcEnabled = bool(arg.swcEnabled);
      if ('swcSource' in arg) ap.swcSource = num(arg.swcSource);
      if ('countdownSec' in arg) { var cs = Math.max(3, Math.min(60, Math.round(num(arg.countdownSec) || 20))); ap.countdownSec = cs; ap.countdownMs = cs * 1000; }
      if ('stepMode' in arg) { ap.stepMode = bool(arg.stepMode); if (ap.stepMode) ap.needRearm = false; }
      if ('kick' in arg) {
        ap.roundTxAccepted = Number(ap.roundTxAccepted || 0) + 1;
        ap.roundLastAccepted = true; ap.roundLastOkAgeMs = 0;
        ap.simulationTxOk = Number(ap.simulationTxOk || 0) + 1;
        ap.simulationInjected = true; ap.simulationLastTxAgeMs = 0;
      }
      if ('dasReadyBit' in arg) ap.dasReadyBit = num(arg.dasReadyBit);
      if ('dasParkedBit' in arg) ap.dasParkedBit = num(arg.dasParkedBit);
      if ('dasWaitBrakeBit' in arg) ap.dasWaitBrakeBit = num(arg.dasWaitBrakeBit);
      return respond(ap);
    }
    if (path === '/api/away-park/step') {
      var aps = M['/api/away-park/stats'];
      if (aps.engine === 'upstream') return respond({ok:false, error:'上游基线流程没有一步步测试，请切回当前版'}, 409);
      aps.stepMode = true; aps.needRearm = false;
      if (!aps.enabled) {
        aps.enabled = true; aps.autoAuthorized = true; aps.stepIndex = 2;
      } else if (aps.phase === 'idle') {
        if (!aps.slotManual) { aps.slotManual = true; aps.slotOk = true; aps.stepIndex = 3; }
        else {
          aps.phase = 'wait_exit'; aps.stepIndex = 4; aps.reason = 10;
          aps.rewriting = true; aps.simulationActive = true; aps.simulationInjected = true;
          aps.simulationMask = 7; aps.restoreDone = false; aps.sessionRemainMs = 120000;
        }
      } else if (aps.phase === 'wait_exit') {
        var cdMs = Math.max(3000, Math.min(60000, Number(aps.countdownMs) || 20000));
        aps.phase = 'countdown'; aps.stepIndex = 5; aps.reason = 11; aps.countdownRemainMs = cdMs;
        aps._countdownUntil = performance.now() + cdMs;
      } else if (aps.phase === 'countdown') {
        var left = aps._countdownUntil ? Math.max(0, aps._countdownUntil - performance.now()) : Number(aps.countdownRemainMs || 0);
        if (left > 0) return respond({ok:false, error:'倒计时还没结束，请等倒计时结束再点下一步'}, 409);
        aps.phase = 'begin'; aps.request = 12; aps.stepIndex = 6; aps.reason = 2; aps.remainingMs = 120000;
        aps.countdownRemainMs = 0;
        aps.roundTxAccepted = Number(aps.roundTxAccepted || 0) + 1; aps.txOk = Number(aps.txOk || 0) + 1;
      } else if (aps.phase === 'begin' || aps.phase === 'parking') {
        aps.phase = 'done'; aps.request = 0; aps.reason = 3; aps.rewriting = false;
        aps.restoreDone = false; aps.restoreStatus = 'unconfirmed';
      } else if (aps.phase === 'done') {
        aps.phase = 'idle'; aps.stepIndex = 1; aps.slotManual = false; aps.slotOk = false;
        aps.needRearm = false; aps.rewriting = false; aps.restoreDone = true;
        aps.autoResetCount = Number(aps.autoResetCount || 0) + 1;
      }
      return respond(aps);
    }
    if (path === '/api/away-park/begin') {
      var apb = M['/api/away-park/stats'];
      if (!apb.enabled) return respond({ok:false, error:'离车泊入总开关没开'}, 409);
      if (apb.engine === 'upstream') {
        apb.phase = apb.ready ? 'begin' : 'armed';
        apb.request = apb.ready ? 12 : 0;
        apb.remainingMs = 120000; apb.sessionRemainMs = 120000; apb.armRemainMs = 30000;
        apb.txOk = Number(apb.txOk || 0) + 1;
        apb.reason = apb.ready ? 2 : 1;
        apb.lastTxErr = 0; apb.lastTxErrText = '';
        apb.beginCount = Number(apb.beginCount || 0) + 1;
        return respond(apb);
      }
      apb.phase = 'armed'; apb.request = 12; apb.remainingMs = 120000;
      apb.enableRemainMs = 0; apb.sessionRemainMs = 120000;
      apb.state = 1; apb.ready = true; apb.waitBrake = false;
      apb.txOk = Number(apb.txOk || 0) + 1;
      apb.lastTxErr = 0; apb.lastTxErrText = ''; apb.reason = 2;
      apb.rewriting = true; apb.restoreDone = false;
      apb.simulationActive = true; apb.simulationInjected = true; apb.simulationMask = 7;
      apb.beginCount = Number(apb.beginCount || 0) + 1;
      return respond(apb);
    }
    if (path === '/api/away-park/abort') {
      var apa = M['/api/away-park/stats'];
      if (apa.phase === 'idle' || apa.phase === 'done') return respond({ok:false, error:'abort blocked: not active'}, 409);
      apa.phase = 'idle'; apa.request = 0; apa.remainingMs = 0; apa.sessionRemainMs = 0;
      apa.state = 0; apa.rewriting = false; apa.restoreDone = false; apa.restoreStatus = 'unconfirmed';
      apa.simulationActive = false; apa.simulationInjected = false; apa.simulationMask = 0;
      apa.reason = 4; apa.abortCount = Number(apa.abortCount || 0) + 1;
      return respond(apa);
    }
    if (path === '/api/away-park/reset') {
      var apr = M['/api/away-park/stats'];
      apr.phase = 'idle'; apr.request = 0; apr.remainingMs = 0; apr.sessionRemainMs = 0;
      apr.countdownRemainMs = 0; apr.state = 0; apr.ready = false; apr.parked = false;
      apr.waitBrake = false; apr.rewriting = false; apr.restoreDone = true;
      apr.simulationActive = false; apr.simulationInjected = false; apr.simulationMask = 0;
      apr.txOk = 0; apr.txFail = 0; apr.lastTxErr = 0; apr.lastTxErrText = '';
      apr.txFailStreak = 0; apr.faultCount = 0; apr.reason = 0; apr.triggerBlocked = false;
      apr.safetyTest = false; apr.stepMode = false; apr.slotManual = false; apr.slotOk = false;
      apr.needRearm = false; apr.stepIndex = 1; apr.restoreStatus = 'none';
      apr.resetCount = Number(apr.resetCount || 0) + 1;
      apr.autoResetCount = Number(apr.autoResetCount || 0) + 1;
      return respond(apr);
    }
    if (path === '/api/vision-control/update') { M['/api/vision-control/stats'].requestDisabled = bool(arg.disabled); return respond({ok:true}); }
    if (path === '/api/lighting/update') {
      var l = M['/api/lighting/stats'];
      if ('apForcedHighBeam' in arg) l.apForcedHighBeam = bool(arg.apForcedHighBeam);
      if ('highBeamStrobe' in arg) l.highBeamStrobe = bool(arg.highBeamStrobe);
      if ('hornFlash' in arg) l.hornFlash = bool(arg.hornFlash);
      if ('lowBeamFollow' in arg) l.lowBeamFollow = bool(arg.lowBeamFollow);
      if ('rearFogStrobe' in arg) l.rearFogStrobe = bool(arg.rearFogStrobe);
      if ('dynamicBrakeMode' in arg) l.dynamicBrakeMode = num(arg.dynamicBrakeMode);
      if ('hsSpeed' in arg) l.hsHalfMs = num(arg.hsSpeed);
      return respond({ok:true});
    }
    if (path === '/api/fsd-hide/update') {
      var h = M['/api/fsd-hide/stats'];
      if ('enabled' in arg) h.enabled = bool(arg.enabled);
      if ('rewriteGrade' in arg) h.rewriteGrade = bool(arg.rewriteGrade);
      if ('grade' in arg) { h.grade = num(arg.grade); h.targetTier = num(arg.grade); }
      return respond({ok:true});
    }
    if (path === '/api/smartshift/update') {
      var ss = M['/api/smartshift/stats'];
      applyKeys(ss, arg);
      return respond(ss);
    }
    if (path === '/api/system/low-power-enable') { M['/api/system/stats'].lowPowerMode = true; return respond({ok:true}); }
    if (path === '/api/system/low-power-disable') { M['/api/system/stats'].lowPowerMode = false; return respond({ok:true}); }
    if (path === '/api/bms/initial-capacity/update') {
      var b = M['/api/bms/status'];
      var k = Number(arg.kwh);
      if (k > 0) { b.initialFullPackManualKwh = k; b.initialFullPackManualValid = true; b.initialFullPackSource = 'manual'; }
      else { b.initialFullPackManualKwh = 0; b.initialFullPackManualValid = false; b.initialFullPackSource = 'none'; }
      return respond(b);
    }
    if (path === '/api/system/can-gpio/scan') {
      var g = M['/api/system/can-gpio'];
      g.scan = {state:'done', progress:100, step:'检测完成', hits:[{pin:2,edges:24},{pin:3,edges:18},{pin:4,edges:6},{pin:20,edges:22},{pin:21,edges:17},{pin:22,edges:5}], suggested:{tx:[2,3,4],rx:[20,21,22]}, ageMs:0};
      return respond({ok:true}, 202);
    }
    if (path === '/api/system/can-gpio') {
      var map = {tx:[num(arg.tx1),num(arg.tx2),num(arg.tx3)], rx:[num(arg.rx1),num(arg.rx2),num(arg.rx3)]};
      M['/api/system/can-gpio'].active = map;
      M['/api/system/can-gpio'].saved = map;
      M['/api/system/can-gpio'].rebootRequired = true;
      return respond({ok:true, rebooting:true});
    }
    if (path === '/api/researchcapture/start') {
      var c = M['/api/researchcapture/stats'];
      c.state = 'DONE'; c.capturing = false; c.samples = 4096; c.knownIds = 37; c.captureMode = 'PRE_POST';
      c.segment = 1; c.preWindowMs = 2000; c.postWindowMs = 1000; c.rawPreCoverageMs = 2000; c.remainingMs = 0;
      return respond({ok:true});
    }
    if (path === '/api/researchcapture/reset') {
      M['/api/researchcapture/stats'] = {ok:true, capturing:false, state:'IDLE', samples:0, capacity:16384, knownIds:0, captureMode:'-'};
      return respond({ok:true});
    }
    if (path === '/api/profile/select') return respond({ok:true});
    return respond({ok:true});
  }

  window.fetch = function (url, opts) {
    var raw = String(url);
    var m = raw.match(/\/api\/[^?#]*/);
    if (!m) return Promise.resolve(respond('', 404));
    var path = m[0];
    var qi = raw.indexOf('?');
    var arg = {};
    if (qi >= 0) {
      raw.slice(qi + 1).split('&').forEach(function (kv) {
        if (!kv) return;
        var i = kv.indexOf('=');
        var k = decodeURIComponent(i < 0 ? kv : kv.slice(0, i));
        var v = decodeURIComponent(i < 0 ? '' : kv.slice(i + 1));
        arg[k] = v;
      });
    }
    var method = (opts && opts.method) ? String(opts.method).toUpperCase() : 'GET';
    if (path === '/api/researchcapture/log.csv') {
      return Promise.resolve(respond('seq,ms,id_hex,data_hex\n', 200, {'x-p4-can-csv-rows': '0'}));
    }
    if (path === '/api/system/events.csv') {
      return Promise.resolve(respond('seq,uptime_ms,kind,code,level,arg0,arg1\r\n', 200));
    }
    if (path === '/api/system/can-gpio/scan' && method === 'GET') {
      return Promise.resolve(respond(M['/api/system/can-gpio'].scan));
    }
    if (path.startsWith('/api/away-park/')) {
      var view = M['/api/away-park/stats'];
      view.sampleMs = Math.floor(performance.now());
      if (view.phase === 'countdown' && view._countdownUntil) {
        view.countdownRemainMs = Math.max(0, view._countdownUntil - view.sampleMs);
      }
      if (method === 'POST' && view.monitorOnly) return Promise.resolve(respond({ok:false, error:'仅可监测'}, 409));
    }
    if (method === 'POST') return Promise.resolve(handlePost(path, arg));
    if (path === '/api/snapshot') return Promise.resolve(respond(M['/api/snapshot']));
    if (path === '/api/wifi/scan') return Promise.resolve(respond({ok:false, error:'Wi-Fi 已禁用 · 本固件走以太网'}, 409));
    if (Object.prototype.hasOwnProperty.call(M, path)) return Promise.resolve(respond(M[path]));
    return Promise.resolve(respond({ok:true}));
  };
})();
</script>
'''

BADGE = (
    '<div id="offlinePreviewBadge" style="position:fixed;right:10px;bottom:86px;z-index:99998;'
    'pointer-events:none;font:12px/1.4 -apple-system,\'PingFang SC\',\'Microsoft YaHei UI\',sans-serif;'
    'color:#fff;background:rgba(20,20,28,.62);padding:5px 10px;border-radius:999px;'
    'backdrop-filter:blur(8px);-webkit-backdrop-filter:blur(8px);letter-spacing:.2px">'
    '离线预览 · 模拟数据 · P4-3CAN-ETH-V1.1</div>\n'
)


def main():
    html = open(SRC, 'r', encoding='utf-8').read()
    marker = "<script>\n(() => {\n  'use strict';"
    if marker not in html:
        # tolerate CRLF files
        crlf_marker = "<script>\r\n(() => {\r\n  'use strict';"
        if crlf_marker in html:
            marker = crlf_marker
        else:
            print('main script marker not found', file=sys.stderr)
            return 1
    script = MOCK_SCRIPT.replace('__MOCK_JSON__', MOCK_JS)
    html2 = html.replace(marker, script + marker, 1)
    # badge just before </body>
    if '</body>' in html2:
        html2 = html2.replace('</body>', BADGE + '</body>', 1)
    os.makedirs(OUT_DIR, exist_ok=True)
    open(OUT, 'w', encoding='utf-8', newline='\n').write(html2)
    print('preview:', OUT, os.path.getsize(OUT), 'bytes')
    return 0


if __name__ == '__main__':
    sys.exit(main())
