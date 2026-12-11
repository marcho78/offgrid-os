#pragma once

#include "lily/mesh/mesh_service.hpp"
#include "lily/radio/radio_service.hpp"
#include "lily/ui/screen.hpp"

namespace lily::mesh {

void registerMeshScreens(ui::ScreenManager& mgr, MeshService& mesh, radio::RadioService& radio);

namespace detail {
ui::IScreen* createMessagesScreen(MeshService& mesh, radio::RadioService& radio);
ui::IScreen* createConversationScreen(MeshService& mesh, radio::RadioService& radio);
ui::IScreen* createJoinChannelScreen(MeshService& mesh, radio::RadioService& radio);
ui::IScreen* createNodeIdentityScreen(MeshService& mesh);
}  // namespace detail

}  // namespace lily::mesh
