#pragma once
// ─────────────────────────────────────────────────────────────
// 灯光子系统适配层（B1）
// P4 的 lighting_runtime.h 通过 p4Can* / CanFrame / P4_BODY 等符号发帧；本板是
// 2 路（CAN A = MCP2515，CAN B = TWAI），这里把「角色槽」映射到物理路：
//   P4 的角色编号沿用：0 = BODY、1 = CHASSIS、2 = PARTY。
//   本板：CAN A/B 按当前 topology 的角色映射（BODY_CHASSIS: A=BODY,B=CHASSIS；
//   YL: B(VH)=BODY、A=PARTY；PARTY_CHASSIS: A=PARTY,B=CHASSIS）。
//   lightingObserve 的 bus 参数也用同一套角色编号，调用方用 lightingRoleForPhys 转换。
// 注意：p4CanSendFrame 由调用方在 canTxBarrierMutex 持有期间调用（与 P4 相同），
//       所以这里直接发硬件，不再取屏障。
// ─────────────────────────────────────────────────────────────
static constexpr uint8_t P4_BODY = 0u;
static constexpr uint8_t P4_CHASSIS = 1u;
static constexpr uint8_t P4_PARTY = 2u;
static constexpr uint8_t P4_CAN_COUNT = 3u;

struct CanFrame {
  uint32_t can_id = 0;
  uint8_t can_dlc = 0;
  uint8_t data[8] = {};
  uint8_t bus = 0xff;
};

static inline uint8_t lightingRoleOfPhys(uint8_t phys) {
  if (phys == 1u) {
    if (!vehicleProfileTopologyValid(activeVehicleProfile, activeVehicleTopology)) return P4_BODY;
    const VehicleBusRole r = vehicleProfileCanARole(activeVehicleProfile, activeVehicleTopology);
    if (r == VEHICLE_ROLE_BODY || r == VEHICLE_ROLE_VH) return P4_BODY;
    if (r == VEHICLE_ROLE_CHASSIS) return P4_CHASSIS;
    if (r == VEHICLE_ROLE_PARTY) return P4_PARTY;
    return P4_BODY;
  }
  if (phys == 2u) {
    if (!vehicleProfileTopologyValid(activeVehicleProfile, activeVehicleTopology)) return P4_CHASSIS;
    const VehicleBusRole r = vehicleProfileCanBRole(activeVehicleProfile, activeVehicleTopology);
    if (r == VEHICLE_ROLE_BODY || r == VEHICLE_ROLE_VH) return P4_BODY;
    if (r == VEHICLE_ROLE_CHASSIS) return P4_CHASSIS;
    if (r == VEHICLE_ROLE_PARTY) return P4_PARTY;
    return P4_CHASSIS;
  }
  return P4_BODY;
}

// 物理路 1 = CAN A / 2 = CAN B → 角色槽（lightingObserve 用）。
static inline uint8_t lightingRoleForPhys(uint8_t phys) {
  return lightingRoleOfPhys(phys);
}

// 角色槽 → 物理路；找不到返回 0。
static inline uint8_t lightingPhysForRole(uint8_t role) {
  if (lightingRoleOfPhys(1u) == role) return 1u;
  if (lightingRoleOfPhys(2u) == role) return 2u;
  return 0u;
}

static inline bool p4CanAllRunning() {
  return twaiReady && (mcpReady || !MCP2515_PRESENT || canAAbsent);
}

// lighting_runtime 里 `P4_BODY != p4CanBusB()` 判断：CAN B 当前承载的角色槽。
static inline uint8_t p4CanBusB() { return lightingRoleForPhys(2u); }

static inline esp_err_t p4CanSendFrame(const CanFrame *cf) {
  if (!cf) return ESP_ERR_INVALID_ARG;
  const uint8_t phys = lightingPhysForRole(cf->bus);
  if (phys == 1u) {
    if (!mcpReady) return ESP_ERR_INVALID_STATE;
    struct can_frame frame = {};
    frame.can_id = cf->can_id;
    frame.can_dlc = cf->can_dlc;
    memcpy(frame.data, cf->data, 8u);
    return Can_A.sendMessage(&frame) == MCP2515::ERROR_OK ? ESP_OK : ESP_FAIL;
  }
  if (phys == 2u) {
    if (!twaiReady) return ESP_ERR_INVALID_STATE;
    twai_message_t out = {};
    out.identifier = cf->can_id;
    out.extd = 0;
    out.rtr = 0;
    out.data_length_code = cf->can_dlc;
    memcpy(out.data, cf->data, 8u);
    return twai_transmit(&out, 0);
  }
  return ESP_ERR_INVALID_STATE;
}
