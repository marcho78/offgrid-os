#pragma once

#include "lily/gps/gps_service.hpp"
#include "lily/ui/screen.hpp"

namespace lily::gps {

void registerGpsScreens(ui::ScreenManager& mgr, GpsService& gps);

namespace detail {
ui::IScreen* createGpsScreen(GpsService& gps);
ui::IScreen* createGpsSettingsScreen(GpsService& gps);
}  // namespace detail

}  // namespace lily::gps
