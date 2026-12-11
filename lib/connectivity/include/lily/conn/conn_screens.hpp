#pragma once

#include "lily/conn/ble_service.hpp"
#include "lily/conn/companion_bridge.hpp"
#include "lily/conn/map_download_service.hpp"
#include "lily/conn/wifi_service.hpp"
#include "lily/gps/gps_service.hpp"
#include "lily/ui/screen.hpp"

namespace lily::conn {

void registerConnectivityScreens(ui::ScreenManager& mgr,
                                 WifiService& wifi,
                                 BleService& ble,
                                 CompanionBridge& companion);

void registerMapDownloaderScreen(ui::ScreenManager& mgr,
                                 WifiService& wifi,
                                 MapDownloadService& mapDl,
                                 gps::GpsService& gps);

}  // namespace lily::conn
