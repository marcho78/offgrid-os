#pragma once

#include <cstdint>

namespace lily::core {

// Single source of truth for Off Grid OS release metadata & protocol compatibility tags.
inline constexpr const char* kOsName = "Off Grid OS";
inline constexpr const char* kOsAuthor = "Devsec AI";
inline constexpr const char* kOsHandle = "@devsec_ai";
inline constexpr const char* kOsVersion = "0.20.0-beta.2";
inline constexpr const char* kOsTitleVersion = "Off Grid OS 0.20.0-beta.2";
inline constexpr const char* kOsBuildDate = __DATE__;
inline constexpr const char* kOsBuildTime = __TIME__;

// Target board identity & hardware capabilities (also used for Web Console UI & OTA guard)
#if defined(LILYOS_TARGET_HELTEC_V4)
inline constexpr const char* kBoardId = "heltec_v4";
inline constexpr const char* kBoardName = "Heltec WiFi LoRa 32 V4";
inline constexpr int8_t kMaxTxPowerDbm = 28;
inline constexpr bool kHasTouchUi = false;
inline constexpr bool kHasMirror = false;
inline constexpr bool kHasAudio = false;
inline constexpr bool kHasGps = false;  // Runtime-detected when optional L76K module is plugged in
inline constexpr bool kHasSdCard = false;
inline constexpr bool kHasKeyboard = false;
inline constexpr bool kHasLua = false;
#elif defined(LILYOS_TARGET_HELTEC_V3)
inline constexpr const char* kBoardId = "heltec_v3";
inline constexpr const char* kBoardName = "Heltec WiFi LoRa 32 V3";
inline constexpr int8_t kMaxTxPowerDbm = 22;
inline constexpr bool kHasTouchUi = false;
inline constexpr bool kHasMirror = false;
inline constexpr bool kHasAudio = false;
inline constexpr bool kHasGps = false;
inline constexpr bool kHasSdCard = false;
inline constexpr bool kHasKeyboard = false;
inline constexpr bool kHasLua = false;
#else
inline constexpr const char* kBoardId = "tdeck_plus";
inline constexpr const char* kBoardName = "LILYGO T-Deck Plus";
inline constexpr int8_t kMaxTxPowerDbm = 22;
inline constexpr bool kHasTouchUi = true;
inline constexpr bool kHasMirror = true;
inline constexpr bool kHasAudio = true;
inline constexpr bool kHasGps = true;
inline constexpr bool kHasSdCard = true;
inline constexpr bool kHasKeyboard = true;
inline constexpr bool kHasLua = true;
#endif

// Companion / LoRa protocol compatibility targets advertised to mobile apps
// Audited against: Meshtastic v2.7.26 (stable) & MeshCore v1.19.0 (companion proto v14)
inline constexpr const char* kMeshtasticCompatVersion = "2.7.26.offgrid";
inline constexpr uint8_t kMeshCoreCompanionProtoVer = 14U;
inline constexpr const char* kMeshCoreCompanionBuildTag = "22 Dec 2026";
inline constexpr const char* kMeshCoreCompanionFwVer = "v1.19.0";

// Persistent metadata stored per OTA slot (app0 / app1) in NVS namespace "offgrid_ota"
inline constexpr const char* kOtaNvsNamespace = "offgrid_ota";
inline constexpr uint32_t kOtaSlotMetaMagic = 0x4F474F54U;  // 'OGOT'

struct OtaSlotMeta {
  uint32_t magic = kOtaSlotMetaMagic;
  char version[20]{};
  char buildDate[16]{};
  char buildTime[12]{};
  char sha256[65]{};  // Full 64-char SHA-256 hex of flashed .bin (empty for USB builds)
};

}  // namespace lily::core
