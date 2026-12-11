#pragma once

#include "lily/radio/radio_service.hpp"
#include "lily/ui/screen.hpp"

namespace lily::radio {

void registerRadioScreens(ui::ScreenManager& mgr, RadioService& radio);

namespace detail {
ui::IScreen* createRadioLiveScreen(RadioService& radio);
ui::IScreen* createRadioConsoleScreen(RadioService& radio);
ui::IScreen* createRadioConfigScreen(RadioService& radio);
}  // namespace detail

}  // namespace lily::radio
