#pragma once

#include "lily/audio/audio_service.hpp"
#include "lily/ui/screen.hpp"

namespace lily::audio {

void registerAudioInputScreens(ui::ScreenManager& mgr, AudioService& audio);

}  // namespace lily::audio
