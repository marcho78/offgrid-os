#pragma once

#include <cstdint>

namespace lily::core {

// Single source of truth for Off Grid OS release metadata & protocol compatibility tags.
inline constexpr const char* kOsName = "Off Grid OS";
inline constexpr const char* kOsAuthor = "Devsec AI";
inline constexpr const char* kOsHandle = "@devsec_ai";
inline constexpr const char* kOsVersion = "0.12.1";
inline constexpr const char* kOsTitleVersion = "Off Grid OS 0.12.1";
inline constexpr const char* kOsBuildDate = __DATE__;
inline constexpr const char* kOsBuildTime = __TIME__;

// Companion / LoRa protocol compatibility targets advertised to mobile apps
// Audited against: Meshtastic v2.7.26 (stable) & MeshCore v1.19.0 (companion proto v10)
inline constexpr const char* kMeshtasticCompatVersion = "2.7.26.offgrid";
inline constexpr uint8_t kMeshCoreCompanionProtoVer = 10U;
inline constexpr const char* kMeshCoreCompanionBuildTag = "OffGrid 0.9";
inline constexpr const char* kMeshCoreCompanionFwVer = "1.19.0";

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
