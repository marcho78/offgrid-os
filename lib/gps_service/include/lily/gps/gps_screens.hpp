#pragma once

#include <cstddef>
#include <cstdint>
#include "lily/gps/gps_service.hpp"
#include "lily/ui/screen.hpp"

namespace lily::gps {

struct MapNodePin {
  int32_t latE7 = 0;
  int32_t lonE7 = 0;
  uint8_t role = 0;  // 0/1=User, 2=Repeater, 3=Room, 4=Sensor
  char label[10] = "";
  char fullName[28] = "";
  float rssiDbm = -120.0f;
};

using MapNodeProviderFn = size_t (*)(MapNodePin* out, size_t maxCount, void* ctx);

void registerGpsScreens(ui::ScreenManager& mgr,
                        GpsService& gps,
                        MapNodeProviderFn nodeProvider = nullptr,
                        void* nodeProviderCtx = nullptr);

namespace detail {
ui::IScreen* createGpsScreen(GpsService& gps);
ui::IScreen* createGpsMapScreen(GpsService& gps,
                                MapNodeProviderFn nodeProvider,
                                void* nodeProviderCtx);
ui::IScreen* createGpsSettingsScreen(GpsService& gps);
}  // namespace detail

}  // namespace lily::gps
