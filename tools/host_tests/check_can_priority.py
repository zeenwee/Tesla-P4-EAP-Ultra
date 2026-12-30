"""Structural regression guards, not a measurement of on-wire timing."""
from pathlib import Path
import re

SKETCH = Path(__file__).resolve().parents[2] / 'P4-CAN-Universal-v3.29.3'
ino = (SKETCH / (SKETCH.name + '.ino')).read_text(encoding='utf-8')
can = (SKETCH / 'can_runtime.h').read_text(encoding='utf-8')
logic = (SKETCH / 'vehicle_logic.h').read_text(encoding='utf-8')
checks = 0


def check(ok, reason):
    global checks
    checks += 1
    if not ok:
        raise SystemExit('CAN scheduling guard failed: ' + reason)


def between(text, a, b):
    first = text.index(a)
    return text[first:text.index(b, first + len(a))]


def code(text):
    return re.sub(r'//[^\n]*|/\*.*?\*/', '', text, flags=re.S)


for fn in ('canTaskNativeA', 'canTaskTwai'):
    check(re.search(r'xTaskCreatePinnedToCore\(' + fn + r',.*P4_CAN_PRIORITY,.*P4_CAN_CORE\)', can), fn)
check(ino.count('P4_WEB_PRIORITY, &webTaskHandle, P4_WEB_CORE)') == 2, 'web including setup mode')
check('P4_CAN_PRIORITY > P4_SUPERVISOR_PRIORITY' in ino and 'P4_SUPERVISOR_PRIORITY > P4_WEB_PRIORITY' in ino, 'priority checks')
check('P4_CAN_CORE != P4_WEB_CORE' in ino, 'core isolation')
boot = between(ino, 'bool allCanReady = true;', 'BaseType_t retWeb =')
# 2026-12-30 车辆电源状态机：冷启动默认禁止主动发送，开机补发改由监督任务在 ACTIVE 后触发。
check('eapNrBootPrime();' not in code(boot) and 'vehiclePowerRuntimeInit(' in code(ino),
      'boot prime waits for power state machine ACTIVE')
check('vehiclePowerRuntimeTick(' in can and 'eapNrTick();' in can,
      'power state machine tick in supervisor')
rx = code(between(can, 'static void canTaskNativeA(', 'static inline bool recoveryFresh('))
check(rx.count('awayParkTick(') == 1 and rx.index('awayParkTick(') > rx.index('blinkATxTick();'), 'cleanup after periodic service')
ap = code(between(logic, '// ── 离车泊车 runtime', 'static uint8_t countryOverrideModeSnapshot() {'))
check(not re.search(r'\b(vTaskDelay|delay|delayMicroseconds|vTaskDelayUntil|taskYIELD)\s*\(|portMAX_DELAY', ap), 'delay or unbounded wait')
check(all(v.strip() == '0' for v in re.findall(r'xSemaphoreTake\([^,]+,\s*([^)]*)\)', ap)), 'blocking TX mutex')
for file, text in [('CAN', rx), ('CAN driver', (SKETCH / 'p4_can.h').read_text(encoding='utf-8')),
                   ('TX boundary', (SKETCH / 'can_core.h').read_text(encoding='utf-8')), ('boot', boot)]:
    check(not re.search(r'blackbox|eventJournal|diagnosticLog|buildFingerprint', code(text), re.I), 'auxiliary work on ' + file)
for header in SKETCH.glob('blackbox*.h'):
    check(not re.search(r'canTxBarrierMutex|[Tt]ransmit\w*\(|p4CanSend|xSemaphoreTake|vTaskDelay|\bdelay\(|Preferences\b|nvs_set|esp_flash_write', code(header.read_text(encoding='utf-8'))), 'blocking resource or transmit dependency: ' + header.name)
# 0x331 P档补发不得在车辆休眠/总线静默期间动作（gateParked 5 s 后会回落到 true）。
eap = (SKETCH / 'eap_norestart.h').read_text(encoding='utf-8')
tick = code(between(eap, 'static void eapNrTick()', 'static const char *eapNrErrName()'))
check('recoverySleeping' in tick and 'eapNrVehicleAwake(now)' in tick, 'eapNrTick sleep gate present')
check(tick.index('eapNrVehicleAwake(now)') < tick.index('eapNrReplayOnce('), 'eapNrTick sleep gate before TX')
# 2026-12-30 统一发送权限：0x331 补发必须受车辆电源状态机许可约束。
check('vehiclePowerTxAllowedNow()' in tick and
      tick.index('vehiclePowerTxAllowedNow()') < tick.index('eapNrReplayOnce('),
      'eapNrTick power permit before TX')
check('vehiclePowerTxAllowedNow()' in (SKETCH / 'eap_norestart.h').read_text(encoding='utf-8')
      .split('static void eapNrOnVehicleWake()')[1].split('static void eapNrPersistFrame()')[0],
      'wake prime power permit')
# 所有 TWAI 发送都必须经过 p4_can.h 的统一发送许可（唯一入队点，发送前复查）。
canhcode = code((SKETCH / 'p4_can.h').read_text(encoding='utf-8'))
send_a = code(between(canhcode, 'static esp_err_t p4CanSendFrame(', 'static esp_err_t p4CanSendB('))
send_b = code(between(canhcode, 'static esp_err_t p4CanSendB(', '\n}'))
check('vehiclePowerTxAllowedNow()' in send_a and
      send_a.index('vehiclePowerTxAllowedNow()') < send_a.index('twai_transmit_v2('),
      'p4CanSendFrame power permit before enqueue')
check('vehiclePowerTxAllowedNow()' in send_b and
      send_b.index('vehiclePowerTxAllowedNow()') < send_b.index('twai_transmit_v2('),
      'p4CanSendB power permit before enqueue')
for other in list(SKETCH.glob('*.h')) + list(SKETCH.glob('*.ino')):
    if other.name == 'p4_can.h':
        continue
    check('twai_transmit_v2(' not in code(other.read_text(encoding='utf-8')),
          'direct twai_transmit_v2 outside p4_can.h: ' + other.name)
check(can.count('vehiclePowerObserve2e1') >= 3, 'power state observe wired on all three routes')
# 2026-12-24 极限加固：10 Hz 快铺窗口 + RX 入帧即通知监督任务。
check('eapNrFastUntilMs' in tick and 'EAP_NR_FAST_PERIOD_MS' in tick, 'eapNrTick fast 10Hz window')
check('xTaskNotifyGive(canSupervisorHandle)' in can and 'ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100))' in can, 'wake notify supervisor')
check(can.count('canWakeNotifySupervisor();') >= 3, 'rx wake notify wired on all three routes')
# 2026-12-25 CAN3 硬件已修复：标准拓扑 CAN3(PARTY) 发送白名单整体删除，不再有按 ID/开关/降级/测试窗口的拦截。
canh = (SKETCH / 'p4_can.h').read_text(encoding='utf-8')
canhcode = code(canh)
logiccode = code(logic)
check(not (SKETCH / 'can_party_tx_whitelist_pure.h').exists() and 'p4CanPartyTxAllowedPure' not in canhcode
      and 'p4CanPartyTxAllow30a' not in canhcode, 'CAN3 TX whitelist removed')
send = code(between(canh, 'static esp_err_t p4CanSendFrame(', 'static esp_err_t p4CanSendB('))
check('P4_PARTY' not in send and 'p4CanPartyTx' not in send, 'p4CanSendFrame has no CAN3 whitelist branch')
check('p4CanPartyTxAllow30a' not in logiccode and 'awayParkParty30aDegraded' not in logiccode
      and 'awayParkParty30aProbe' not in logiccode, 'no party30a whitelist/probe conditions')
print(f'CAN scheduling guards={checks}, failures=0, skipped=0 (source only)')
