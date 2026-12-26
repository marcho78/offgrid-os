#pragma once

#include <cstddef>
#include <cstdint>
#include "lily/core/mesh_types.hpp"

namespace lily::core {

enum class CatalogCategory : uint8_t {
  WcMesh = 0,
  SoCal = 1,
  TechEmComm = 2,
  Meshtastic = 3,
};

struct CatalogEntry {
  MeshProtocol protocol;
  CatalogCategory category;
  const char* name;
  const char* desc;
};

inline constexpr CatalogEntry kChannelCatalog[] = {
    // WCMesh official public MeshCore #hashtag channels (wcmesh.com)
    {MeshProtocol::MeshCore, CatalogCategory::WcMesh, "#public",
     "Primary open MeshCore public chat"},
    {MeshProtocol::MeshCore, CatalogCategory::WcMesh, "#test",
     "Signal reach, hop & ACK testing"},
    {MeshProtocol::MeshCore, CatalogCategory::WcMesh, "#meshbud",
     "WCMesh community & companion chat"},
    {MeshProtocol::MeshCore, CatalogCategory::WcMesh, "#emergency",
     "Emergency alerts ONLY (no casual chat)"},
    {MeshProtocol::MeshCore, CatalogCategory::WcMesh, "#socalalert",
     "SoCal non-emergency regional alerts"},
    {MeshProtocol::MeshCore, CatalogCategory::WcMesh, "#breakingnews",
     "Major breaking & global event updates"},
    {MeshProtocol::MeshCore, CatalogCategory::WcMesh, "#emcommplanning",
     "Emergency comms planning & nets"},
    {MeshProtocol::MeshCore, CatalogCategory::WcMesh, "#prepping",
     "Preparedness & off-grid readiness"},
    {MeshProtocol::MeshCore, CatalogCategory::WcMesh, "#3dprinting",
     "3D-printed cases & node builds"},

    // SoCal & West Coast regional rooms
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#socal", "General Southern California room"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#wcmesh", "West Coast Mesh general room"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#losangeles", "Greater Los Angeles"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#sfv", "San Fernando Valley"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#sgv", "San Gabriel Valley"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#tujunga",
     "Sunland-Tujunga & Verdugo foothills"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#glendale", "Glendale area"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#burbank", "Burbank area"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#pasadena", "Pasadena & foothills"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#orangecounty", "Orange County"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#sandiego", "San Diego County"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#inlandempire", "Inland Empire"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#ventura", "Ventura County"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#southbay", "LA South Bay"},
    {MeshProtocol::MeshCore, CatalogCategory::SoCal, "#bayarea", "SF Bay Area"},

    // Radio, Tech, EmComm & Outdoors
    {MeshProtocol::MeshCore, CatalogCategory::TechEmComm, "#ham", "Amateur radio operators"},
    {MeshProtocol::MeshCore, CatalogCategory::TechEmComm, "#gmrs", "GMRS & family radio"},
    {MeshProtocol::MeshCore, CatalogCategory::TechEmComm, "#ares", "ARES / RACES emergency nets"},
    {MeshProtocol::MeshCore, CatalogCategory::TechEmComm, "#cert", "CERT neighborhood response"},
    {MeshProtocol::MeshCore, CatalogCategory::TechEmComm, "#weather", "Weather & storm spotting"},
    {MeshProtocol::MeshCore, CatalogCategory::TechEmComm, "#offroad", "4x4 trails & overlanding"},
    {MeshProtocol::MeshCore, CatalogCategory::TechEmComm, "#hiking", "Backcountry & trail comms"},
    {MeshProtocol::MeshCore, CatalogCategory::TechEmComm, "#solar", "Solar repeaters & power"},
    {MeshProtocol::MeshCore, CatalogCategory::TechEmComm, "#hardware", "Boards, antennas & RF"},
    {MeshProtocol::MeshCore, CatalogCategory::TechEmComm, "#offgrid", "Off Grid OS users"},
    {MeshProtocol::MeshCore, CatalogCategory::TechEmComm, "#meshbot", "Automated bots & info"},

    // Meshtastic public channels (default AQ== key)
    {MeshProtocol::Meshtastic, CatalogCategory::Meshtastic, "LongFast",
     "US LongFast default (906.875 MHz, AQ==)"},
    {MeshProtocol::Meshtastic, CatalogCategory::Meshtastic, "LongTurbo",
     "SoCalMesh primary (908.750 MHz, AQ==)"},
    {MeshProtocol::Meshtastic, CatalogCategory::Meshtastic, "Public",
     "Open secondary channel (0x23, AQ==)"},
    {MeshProtocol::Meshtastic, CatalogCategory::Meshtastic, "SoCalMesh",
     "SoCalMesh regional channel (AQ==)"},
    {MeshProtocol::Meshtastic, CatalogCategory::Meshtastic, "SoCalAlerts",
     "SoCalMesh regional alerts (AQ==)"},
};

inline constexpr size_t channelCatalogCount() {
  return sizeof(kChannelCatalog) / sizeof(kChannelCatalog[0]);
}

inline const char* catalogCategoryLabel(CatalogCategory cat) {
  switch (cat) {
    case CatalogCategory::WcMesh:
      return "WCMesh";
    case CatalogCategory::SoCal:
      return "SoCal";
    case CatalogCategory::TechEmComm:
      return "Tech";
    case CatalogCategory::Meshtastic:
      return "MT";
    default:
      return "All";
  }
}

}  // namespace lily::core
