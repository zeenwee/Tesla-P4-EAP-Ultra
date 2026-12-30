#pragma once
#include <esp_app_desc.h>

// The loader writes the ELF hash into esp_app_desc_t. Read only that descriptor,
// never hash a partition on the device or run work in the CAN task/boot path.
#if defined(CONFIG_ESP32P4_SELECTS_REV_LESS_V3) && CONFIG_ESP32P4_SELECTS_REV_LESS_V3
#define P4_FW_VARIANT "legacy"
#else
#define P4_FW_VARIANT "rev3"
#endif
// 构建号来自独立的 src/build_stamp.c（build.ps1 每次生成 "B...-<variant>"）。
// 这样每次构建只重编这个极小的 C 文件 + 链接，不再因为 -DP4_BUILD_STAMP 变化
// 让 arduino-cli 判定 build options 改变而全量重编 core/libraries/sketch。
extern "C" const char P4_BUILD_ID_VALUE[];

static void appendFirmwareIdentity(JsonWriterArduino &jw) {
  char elf[65] = {};
  const esp_app_desc_t *desc = esp_app_get_description();
  if (desc && desc->magic_word == ESP_APP_DESC_MAGIC_WORD) {
    static constexpr char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < sizeof(desc->app_elf_sha256); ++i) {
      const uint8_t v = desc->app_elf_sha256[i];
      elf[2 * i] = hex[v >> 4];
      elf[2 * i + 1] = hex[v & 15];
    }
  }
  jw.string("fwVersion", FW_VERSION);
  jw.string("buildId", P4_BUILD_ID_VALUE);
  jw.string("buildVariant", P4_FW_VARIANT);
  jw.string("compiledAt", __DATE__ " " __TIME__);
  jw.string("elfSha256", elf);
  jw.string("uiSha256", INDEX_HTML_SHA256);
  jw.u32("chipRevision", ESP.getChipRevision());
}
