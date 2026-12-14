#pragma once

#include "lily/audio/audio_service.hpp"
#include "lily/conn/ble_service.hpp"
#include "lily/conn/companion_bridge.hpp"
#include "lily/conn/map_download_service.hpp"
#include "lily/conn/web_console_server.hpp"
#include "lily/conn/wifi_service.hpp"
#include "lily/gps/gps_service.hpp"
#include "lily/mesh/mesh_service.hpp"
#include "lily/mesh/secure_note_service.hpp"
#include "lily/radio/radio_service.hpp"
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

void registerFilesAndNotesScreens(ui::ScreenManager& mgr,
                                  audio::AudioService& audio,
                                  mesh::MeshService* mesh = nullptr,
                                  mesh::SecureNoteService* secNotes = nullptr);

void registerSystemSettingsScreens(ui::ScreenManager& mgr,
                                   radio::RadioService& radio,
                                   mesh::MeshService& mesh,
                                   gps::GpsService& gps,
                                   audio::AudioService& audio,
                                   WifiService& wifi,
                                   BleService& ble,
                                   CompanionBridge& companion,
                                   WebConsoleServer* webConsole = nullptr);

}  // namespace lily::conn
