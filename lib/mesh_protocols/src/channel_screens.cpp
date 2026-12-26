#if !defined(LILYOS_HEADLESS)
#include "lily/mesh/mesh_screens.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include "lily/core/channel_catalog.hpp"
#include "lily/core/crypto_primitives.hpp"
#include "lily/core/settings_model.hpp"
#include "lily/ui/components.hpp"
#include "lily/ui/theme.hpp"

namespace lily::mesh {

namespace {

using namespace lily::ui;

MeshService* gBoundMesh = nullptr;
radio::RadioService* gBoundRadio = nullptr;

void clearChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

void goBack(void* ctx) {
  static_cast<ScreenManager*>(ctx)->pop();
}

lv_obj_t* createInputField(lv_obj_t* parent,
                           const char* labelText,
                           const char* placeholder,
                           uint32_t maxLen,
                           lv_group_t* group) {
  lv_obj_t* box = lv_obj_create(parent);
  clearChrome(box);
  lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(box, 3, 0);

  lv_obj_t* lbl = lv_label_create(box);
  lv_label_set_text(lbl, labelText);
  lv_obj_set_style_text_font(lbl, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(colors::kTextSecondary), 0);

  lv_obj_t* ta = lv_textarea_create(box);
  lv_textarea_set_one_line(ta, true);
  lv_textarea_set_max_length(ta, maxLen);
  lv_textarea_set_placeholder_text(ta, placeholder);
  lv_obj_set_size(ta, LV_PCT(100), 28);
  lv_obj_set_style_radius(ta, 8, 0);
  lv_obj_set_style_bg_color(ta, lv_color_hex(colors::kTile), 0);
  lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(ta, lv_color_hex(colors::kDivider), 0);
  lv_obj_set_style_border_width(ta, 1, 0);
  lv_obj_set_style_border_color(ta, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
  lv_obj_set_style_border_width(ta, 2, LV_STATE_FOCUS_KEY);
  lv_obj_set_style_pad_top(ta, 5, 0);
  lv_obj_set_style_pad_bottom(ta, 4, 0);
  lv_obj_set_style_pad_left(ta, 8, 0);
  lv_obj_set_style_pad_right(ta, 8, 0);
  lv_obj_set_style_text_font(ta, Theme::fontBody12(), 0);
  lv_obj_set_style_text_color(ta, lv_color_hex(colors::kTextPrimary), 0);
  lv_obj_set_style_text_color(ta, lv_color_hex(colors::kTextMuted), LV_PART_TEXTAREA_PLACEHOLDER);
  lv_obj_set_style_border_color(ta, lv_color_hex(colors::kPrimary), LV_PART_CURSOR);
  lv_obj_set_scroll_on_focus(ta, true);
  lv_obj_add_event_cb(
      ta,
      [](lv_event_t* e) {
        lv_obj_t* t = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
        if (t != nullptr) lv_group_focus_obj(t);
      },
      LV_EVENT_PRESSED, nullptr);
  lv_group_add_obj(group, ta);
  return ta;
}

// ============================================================
// JoinChannelScreen
// ============================================================

class JoinChannelScreen final : public IScreen {
 public:
  JoinChannelScreen(MeshService& mesh, radio::RadioService& radio) : mesh_(mesh), radio_(radio) {}

  core::ScreenId id() const override { return core::ScreenId::JoinChannel; }
  const char* title() const override { return "Join Channel"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;
    group_ = group;

    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_set_style_pad_row(root, 0, 0);

    AppHeaderParts hdr = createAppHeader(root, "Join Channel", false, goBack, &mgr, group);
    protoBadge_ = lv_label_create(hdr.rightSlot);
    lv_obj_set_style_text_font(protoBadge_, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(protoBadge_, lv_color_hex(colors::kPrimary), 0);

    scroll_ = lv_obj_create(root);
    clearChrome(scroll_);
    lv_obj_set_size(scroll_, layout::kScreenW, layout::kScreenH - layout::kStatusBarH - layout::kHeaderH);
    lv_obj_set_scrollable(scroll_, true);
    lv_obj_set_scroll_dir(scroll_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(scroll_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_top(scroll_, 4, 0);
    lv_obj_set_style_pad_bottom(scroll_, 14, 0);
    lv_obj_set_style_pad_left(scroll_, 10, 0);
    lv_obj_set_style_pad_right(scroll_, 10, 0);
    lv_obj_set_flex_flow(scroll_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(scroll_, 8, 0);

    rebuild();
  }

  void onShow(ScreenManager& mgr) override {
    (void)mgr;
    catFilter_ = (mesh_.activeProtocol() == core::MeshProtocol::Meshtastic)
                     ? core::CatalogCategory::Meshtastic
                     : core::CatalogCategory::WcMesh;
    lastRev_ = 0xFFFFFFFFU;
    rebuild();
  }

  void onTick(uint32_t nowMs, ScreenManager& mgr) override {
    (void)nowMs;
    (void)mgr;
    // Only auto-rebuild when textareas aren't actively being typed into
    if (mesh_.revision() != lastRev_) {
      lv_obj_t* focused = (group_ != nullptr) ? lv_group_get_focused(group_) : nullptr;
      if (focused != nameTa_ && focused != keyTa_) {
        rebuild();
      }
    }
  }

 private:
  void rebuild() {
    lastRev_ = mesh_.revision();
    const core::MeshProtocol proto = mesh_.activeProtocol();
    const bool isMc = (proto == core::MeshProtocol::MeshCore);
    const auto& rc = radio_.config();
    char hdrBadge[28];
    snprintf(hdrBadge, sizeof(hdrBadge), "%s %lu.%03lu", isMc ? "MC" : "MT",
             static_cast<unsigned long>(rc.freqKhz / 1000U),
             static_cast<unsigned long>(rc.freqKhz % 1000U));
    lv_label_set_text(protoBadge_, hdrBadge);

    nameTa_ = nullptr;
    keyTa_ = nullptr;
    lv_obj_clean(scroll_);

    // 1. Verified / Named Channels Heard On Air (only joinable named channels shown as buttons)
    size_t namedHints = 0;
    size_t privateHints = 0;
    for (size_t i = 0; i < mesh_.heardHintCount(); ++i) {
      const auto* h = mesh_.heardHintAt(i);
      if (h != nullptr && h->protocol == proto) {
        if (h->suggestedName[0] != '\0') ++namedHints;
        else ++privateHints;
      }
    }

    if (namedHints > 0) {
      createSectionHeader(scroll_, "DISCOVERED PUBLIC CHANNELS");
      lv_obj_t* hintCard = createGroupedList(scroll_, 300);
      size_t idx = 0;
      for (size_t i = 0; i < mesh_.heardHintCount(); ++i) {
        const auto* h = mesh_.heardHintAt(i);
        if (h == nullptr || h->protocol != proto || h->suggestedName[0] == '\0') continue;

        lv_obj_t* row = lv_button_create(hintCard);
        clearChrome(row);
        lv_obj_set_size(row, LV_PCT(100), 40);
        lv_obj_set_style_pad_left(row, 10, 0);
        lv_obj_set_style_pad_right(row, 10, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_add_style(row, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
        lv_obj_add_style(row, Theme::pressedStyle(), LV_STATE_PRESSED);
        if (idx > 0) {
          lv_obj_set_style_border_color(row, lv_color_hex(colors::kDivider), 0);
          lv_obj_set_style_border_width(row, 1, 0);
          lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
        }
        lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
        lv_obj_add_event_cb(row, onHintClick, LV_EVENT_CLICKED, this);

        lv_obj_t* col = lv_obj_create(row);
        clearChrome(col);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_event_bubble(col, true);

        char tBuf[40];
        snprintf(tBuf, sizeof(tBuf), "%s (0x%02X)", h->suggestedName, h->hashByte);
        lv_obj_t* tLbl = lv_label_create(col);
        lv_label_set_text(tLbl, tBuf);
        lv_obj_set_style_text_font(tLbl, Theme::fontBody12(), 0);
        lv_obj_set_style_text_color(tLbl, lv_color_hex(colors::kTextPrimary), 0);
        lv_obj_set_event_bubble(tLbl, true);

        char sBuf[64];
        snprintf(sBuf, sizeof(sBuf), "%u pkts · %d dBm · Verified · Tap to join",
                 static_cast<unsigned>(h->packetCount),
                 static_cast<int>(std::lround(h->lastRssiDbm)));
        lv_obj_t* sLbl = lv_label_create(col);
        lv_label_set_text(sLbl, sBuf);
        lv_obj_set_style_text_font(sLbl, Theme::fontLabel10(), 0);
        lv_obj_set_style_text_color(sLbl, lv_color_hex(colors::kPrimary), 0);
        lv_obj_set_event_bubble(sLbl, true);

        lv_group_add_obj(group_, row);
        ++idx;
      }
    }

    // 2. Categorized Channel Catalog (WCMesh / SoCal / Tech / Meshtastic)
    char catHdr[44];
    snprintf(catHdr, sizeof(catHdr), "CHANNEL CATALOG (%u / %u)",
             static_cast<unsigned>(mesh_.channelCount()),
             static_cast<unsigned>(MeshService::kMaxChannels));
    createSectionHeader(scroll_, catHdr);

    lv_obj_t* catBar = lv_obj_create(scroll_);
    clearChrome(catBar);
    lv_obj_set_size(catBar, 300, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(catBar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(catBar, 5, 0);

    static constexpr core::CatalogCategory kCats[4] = {
        core::CatalogCategory::WcMesh,
        core::CatalogCategory::SoCal,
        core::CatalogCategory::TechEmComm,
        core::CatalogCategory::Meshtastic,
    };
    for (size_t i = 0; i < 4; ++i) {
      const bool active = (kCats[i] == catFilter_);
      lv_obj_t* pill = lv_button_create(catBar);
      clearChrome(pill);
      lv_obj_set_flex_grow(pill, 1);
      lv_obj_set_height(pill, 24);
      lv_obj_set_style_radius(pill, 12, 0);
      lv_obj_set_style_bg_color(pill, lv_color_hex(active ? colors::kPrimary : colors::kChipBg), 0);
      lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
      lv_obj_set_style_border_color(
          pill, lv_color_hex(active ? colors::kPrimary : colors::kChipBorder), 0);
      lv_obj_set_style_border_width(pill, 1, 0);
      lv_obj_set_style_outline_color(pill, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
      lv_obj_set_style_outline_width(pill, 2, LV_STATE_FOCUS_KEY);
      lv_obj_set_user_data(pill, reinterpret_cast<void*>(static_cast<uintptr_t>(kCats[i])));
      lv_obj_add_event_cb(pill, onCatTabClick, LV_EVENT_CLICKED, this);

      lv_obj_t* pl = lv_label_create(pill);
      lv_label_set_text(pl, core::catalogCategoryLabel(kCats[i]));
      lv_obj_set_style_text_font(pl, Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(
          pl, lv_color_hex(active ? colors::kOnPrimary : colors::kChipFg), 0);
      lv_obj_center(pl);
      lv_obj_set_event_bubble(pl, true);
      lv_group_add_obj(group_, pill);
    }

    lv_obj_t* catCard = createGroupedList(scroll_, 300);
    size_t catRowIdx = 0;
    for (size_t i = 0; i < core::channelCatalogCount(); ++i) {
      const auto& entry = core::kChannelCatalog[i];
      if (entry.category != catFilter_) continue;

      bool joined = false;
      for (size_t j = 0; j < mesh_.channelCount(); ++j) {
        const auto* c = mesh_.channelAt(j);
        if (c != nullptr && c->protocol == entry.protocol &&
            strcasecmp(c->name, entry.name) == 0) {
          joined = true;
          break;
        }
      }

      lv_obj_t* row = lv_button_create(catCard);
      clearChrome(row);
      lv_obj_set_size(row, LV_PCT(100), 38);
      lv_obj_set_style_pad_left(row, 10, 0);
      lv_obj_set_style_pad_right(row, 8, 0);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                            LV_FLEX_ALIGN_CENTER);
      lv_obj_add_style(row, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
      lv_obj_add_style(row, Theme::pressedStyle(), LV_STATE_PRESSED);
      if (catRowIdx > 0) {
        lv_obj_set_style_border_color(row, lv_color_hex(colors::kDivider), 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
      }
      lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
      lv_obj_add_event_cb(row, onCatalogRowClick, LV_EVENT_CLICKED, this);

      lv_obj_t* col = lv_obj_create(row);
      clearChrome(col);
      lv_obj_set_flex_grow(col, 1);
      lv_obj_set_height(col, LV_SIZE_CONTENT);
      lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_event_bubble(col, true);

      lv_obj_t* tLbl = lv_label_create(col);
      lv_label_set_text(tLbl, entry.name);
      lv_obj_set_style_text_font(tLbl, Theme::fontBody12(), 0);
      lv_obj_set_style_text_color(tLbl, lv_color_hex(colors::kTextPrimary), 0);
      lv_obj_set_event_bubble(tLbl, true);

      lv_obj_t* dLbl = lv_label_create(col);
      lv_label_set_text(dLbl, entry.desc);
      lv_label_set_long_mode(dLbl, LV_LABEL_LONG_CLIP);
      lv_obj_set_width(dLbl, 214);
      lv_obj_set_style_text_font(dLbl, Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(dLbl, lv_color_hex(colors::kTextSecondary), 0);
      lv_obj_set_event_bubble(dLbl, true);

      lv_obj_t* badge = lv_label_create(row);
      lv_label_set_text(badge, joined ? "Joined" : "+ Join");
      lv_obj_set_style_text_font(badge, Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(
          badge, lv_color_hex(joined ? colors::kTextMuted : colors::kPrimary), 0);
      lv_obj_set_event_bubble(badge, true);

      lv_group_add_obj(group_, row);
      ++catRowIdx;
    }

    // 3. Custom Channel Form
    createSectionHeader(scroll_, "JOIN CUSTOM CHANNEL");
    lv_obj_t* formCard = createGroupedList(scroll_, 300);
    lv_obj_set_style_pad_all(formCard, 10, 0);
    lv_obj_set_style_pad_row(formCard, 8, 0);

    nameTa_ = createInputField(formCard, "Channel Name", isMc ? "e.g. #socal or Private" : "e.g. SoCal or LongTurbo",
                               20, group_);
    keyTa_ = createInputField(
        formCard, isMc ? "Secret Key (blank = #hashtag)" : "PSK (blank = AQ== default)",
        isMc ? "Blank for #hashtag, or 32-hex" : "AQ== or Base64 / Hex key", 64, group_);

    // Bright cyan Join Channel button (NO clearChrome!)
    lv_obj_t* joinBtn = lv_button_create(formCard);
    lv_obj_set_scrollable(joinBtn, false);
    lv_obj_add_style(joinBtn, Theme::primaryBtnStyle(), 0);
    lv_obj_add_style(joinBtn, Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_set_size(joinBtn, LV_PCT(100), 30);
    lv_obj_set_style_radius(joinBtn, 10, 0);
    lv_obj_set_style_outline_color(joinBtn, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(joinBtn, 2, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        joinBtn,
        [](lv_event_t* e) {
          static_cast<JoinChannelScreen*>(lv_event_get_user_data(e))->submitCustomChannel();
        },
        LV_EVENT_CLICKED, this);

    lv_obj_t* jLbl = lv_label_create(joinBtn);
    lv_label_set_text(jLbl, "Join Channel");
    lv_obj_set_style_text_font(jLbl, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(jLbl, lv_color_hex(colors::kOnPrimary), 0);
    lv_obj_center(jLbl);
    lv_obj_set_event_bubble(jLbl, true);
    lv_group_add_obj(group_, joinBtn);

    // 4. Joined Channels list with Leave option for custom channels
    createSectionHeader(scroll_, "JOINED CHANNELS");
    lv_obj_t* joinedCard = createGroupedList(scroll_, 300);
    size_t rowIdx = 0;
    for (size_t i = 0; i < mesh_.channelCount(); ++i) {
      const auto* ch = mesh_.channelAt(i);
      if (ch == nullptr || ch->protocol != proto) continue;

      lv_obj_t* row = lv_obj_create(joinedCard);
      clearChrome(row);
      lv_obj_set_size(row, LV_PCT(100), 36);
      lv_obj_set_style_pad_left(row, 10, 0);
      lv_obj_set_style_pad_right(row, 8, 0);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                            LV_FLEX_ALIGN_CENTER);
      if (rowIdx > 0) {
        lv_obj_set_style_border_color(row, lv_color_hex(colors::kDivider), 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
      }

      char nmBuf[36];
      snprintf(nmBuf, sizeof(nmBuf), "%s  (0x%02X)", ch->name, ch->hashByte);
      lv_obj_t* nmLbl = lv_label_create(row);
      lv_label_set_text(nmLbl, nmBuf);
      lv_obj_set_style_text_font(nmLbl, Theme::fontBody12(), 0);
      lv_obj_set_style_text_color(nmLbl, lv_color_hex(colors::kTextPrimary), 0);

      if (ch->isDefault) {
        lv_obj_t* pLbl = lv_label_create(row);
        lv_label_set_text(pLbl, "Primary");
        lv_obj_set_style_text_font(pLbl, Theme::fontLabel10(), 0);
        lv_obj_set_style_text_color(pLbl, lv_color_hex(colors::kTextSecondary), 0);
      } else {
        lv_obj_t* rmBtn = lv_button_create(row);
        clearChrome(rmBtn);
        lv_obj_set_size(rmBtn, LV_SIZE_CONTENT, 22);
        lv_obj_set_style_radius(rmBtn, 8, 0);
        lv_obj_set_style_bg_color(rmBtn, lv_color_hex(colors::kTile), 0);
        lv_obj_set_style_bg_opa(rmBtn, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_left(rmBtn, 8, 0);
        lv_obj_set_style_pad_right(rmBtn, 8, 0);
        lv_obj_set_style_outline_color(rmBtn, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_width(rmBtn, 2, LV_STATE_FOCUS_KEY);
        lv_obj_set_user_data(rmBtn, reinterpret_cast<void*>(static_cast<uintptr_t>(ch->id)));
        lv_obj_add_event_cb(rmBtn, onLeaveClick, LV_EVENT_CLICKED, this);

        lv_obj_t* rLbl = lv_label_create(rmBtn);
        lv_label_set_text(rLbl, "Leave");
        lv_obj_set_style_text_font(rLbl, Theme::fontLabel10(), 0);
        lv_obj_set_style_text_color(rLbl, lv_color_hex(colors::kTxFg), 0);
        lv_obj_center(rLbl);
        lv_obj_set_event_bubble(rLbl, true);
        lv_group_add_obj(group_, rmBtn);
      }
      ++rowIdx;
    }

    // 5. Private / Unlisted Encrypted Traffic Summary (replaces noisy Unknown Hash rows)
    if (privateHints > 0) {
      createSectionHeader(scroll_, "PRIVATE / UNLISTED TRAFFIC");
      lv_obj_t* privCard = createGroupedList(scroll_, 300);
      lv_obj_set_style_pad_all(privCard, 10, 0);
      lv_obj_set_style_pad_row(privCard, 4, 0);

      char pHdr[48];
      snprintf(pHdr, sizeof(pHdr), "%u private/unlisted channel%s active",
               static_cast<unsigned>(privateHints), privateHints == 1 ? "" : "s");
      lv_obj_t* tLbl = lv_label_create(privCard);
      lv_label_set_text(tLbl, pHdr);
      lv_obj_set_style_text_font(tLbl, Theme::fontBody12(), 0);
      lv_obj_set_style_text_color(tLbl, lv_color_hex(colors::kTextPrimary), 0);

      lv_obj_t* expLbl = lv_label_create(privCard);
      lv_label_set_text(
          expLbl,
          "Channel names are never sent over the air. Ask the group for its #hashtag or key and enter it above.");
      lv_label_set_long_mode(expLbl, LV_LABEL_LONG_WRAP);
      lv_obj_set_width(expLbl, 280);
      lv_obj_set_style_text_font(expLbl, Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(expLbl, lv_color_hex(colors::kTextSecondary), 0);

      char hexList[96] = "Hashes: ";
      size_t pos = std::strlen(hexList);
      bool first = true;
      for (size_t i = 0; i < mesh_.heardHintCount(); ++i) {
        const auto* h = mesh_.heardHintAt(i);
        if (h == nullptr || h->protocol != proto || h->suggestedName[0] != '\0') continue;
        const int n = snprintf(hexList + pos, sizeof(hexList) - pos, "%s0x%02X",
                               first ? "" : ", ", h->hashByte);
        if (n <= 0 || static_cast<size_t>(n) >= sizeof(hexList) - pos) break;
        pos += static_cast<size_t>(n);
        first = false;
      }
      lv_obj_t* hLbl = lv_label_create(privCard);
      lv_label_set_text(hLbl, hexList);
      lv_label_set_long_mode(hLbl, LV_LABEL_LONG_WRAP);
      lv_obj_set_width(hLbl, 280);
      lv_obj_set_style_text_font(hLbl, Theme::fontMono12(), 0);
      lv_obj_set_style_text_color(hLbl, lv_color_hex(colors::kTextMuted), 0);
    }
  }

  void joinByProtoNameAndKey(core::MeshProtocol targetProto, const char* name, const char* key) {
    uint8_t newId = 0;
    core::Error err = core::Error::InvalidArg;
    if (targetProto == core::MeshProtocol::MeshCore) {
      if (key == nullptr || key[0] == '\0') {
        err = mesh_.addMeshCoreHashtagChannel(name, &newId);
      } else {
        err = mesh_.addMeshCorePskChannel(name, key, &newId);
      }
    } else {
      err = mesh_.addMeshtasticChannel(name, key, &newId);
    }

    if (err == core::Error::Ok) {
      const auto* ch = mesh_.findChannelById(newId);
      char toast[48];
      snprintf(toast, sizeof(toast), "Joined %s (0x%02X)", ch ? ch->name : name,
               ch ? ch->hashByte : 0U);
      mgr_->showToast(toast, ToastTone::Success, 2000);
      rebuild();
    } else if (err == core::Error::OutOfMemory) {
      char limMsg[40];
      snprintf(limMsg, sizeof(limMsg), "Max %u channels reached",
               static_cast<unsigned>(MeshService::kMaxChannels));
      mgr_->showToast(limMsg, ToastTone::Warn);
    } else {
      mgr_->showToast("Invalid channel name or key", ToastTone::Alert);
    }
  }

  void joinByNameAndKey(const char* name, const char* key) {
    joinByProtoNameAndKey(mesh_.activeProtocol(), name, key);
  }

  void submitCustomChannel() {
    if (nameTa_ == nullptr || keyTa_ == nullptr) return;
    const char* name = lv_textarea_get_text(nameTa_);
    const char* key = lv_textarea_get_text(keyTa_);
    if (name == nullptr || name[0] == '\0') {
      mgr_->showToast("Enter a channel name", ToastTone::Warn);
      lv_group_focus_obj(nameTa_);
      return;
    }
    joinByNameAndKey(name, key);
  }

  static void onCatTabClick(lv_event_t* e) {
    auto* self = static_cast<JoinChannelScreen*>(lv_event_get_user_data(e));
    lv_obj_t* pill = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || pill == nullptr) return;
    self->catFilter_ = static_cast<core::CatalogCategory>(
        reinterpret_cast<uintptr_t>(lv_obj_get_user_data(pill)));
    self->rebuild();
  }

  static void onCatalogRowClick(lv_event_t* e) {
    auto* self = static_cast<JoinChannelScreen*>(lv_event_get_user_data(e));
    lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || row == nullptr) return;
    const size_t idx = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(row)));
    if (idx >= core::channelCatalogCount()) return;
    const auto& entry = core::kChannelCatalog[idx];
    self->joinByProtoNameAndKey(entry.protocol, entry.name, "");
  }

  static void onHintClick(lv_event_t* e) {
    auto* self = static_cast<JoinChannelScreen*>(lv_event_get_user_data(e));
    lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || row == nullptr) return;
    const size_t idx = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(row)));
    const auto* h = self->mesh_.heardHintAt(idx);
    if (h == nullptr) return;
    if (h->suggestedName[0] != '\0') {
      self->joinByNameAndKey(h->suggestedName, "");
    } else if (self->nameTa_ != nullptr) {
      self->mgr_->showToast("Enter channel name & PSK", ToastTone::Info);
      lv_group_focus_obj(self->nameTa_);
    }
  }

  static void onLeaveClick(lv_event_t* e) {
    auto* self = static_cast<JoinChannelScreen*>(lv_event_get_user_data(e));
    lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || btn == nullptr) return;
    const uint8_t id = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)));
    if (self->mesh_.removeChannel(id) == core::Error::Ok) {
      self->mgr_->showToast("Channel removed", ToastTone::Info, 1600);
      self->rebuild();
    }
  }

  MeshService& mesh_;
  radio::RadioService& radio_;
  ScreenManager* mgr_ = nullptr;
  lv_group_t* group_ = nullptr;
  lv_obj_t* protoBadge_ = nullptr;
  lv_obj_t* scroll_ = nullptr;
  lv_obj_t* nameTa_ = nullptr;
  lv_obj_t* keyTa_ = nullptr;
  core::CatalogCategory catFilter_ = core::CatalogCategory::WcMesh;
  uint32_t lastRev_ = 0;
};

// ============================================================
// NodeIdentityScreen
// ============================================================

class NodeIdentityScreen final : public IScreen {
 public:
  explicit NodeIdentityScreen(MeshService& mesh) : mesh_(mesh) {}

  core::ScreenId id() const override { return core::ScreenId::NodeIdentity; }
  const char* title() const override { return "Node Identity"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;

    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_set_style_pad_row(root, 0, 0);

    createAppHeader(root, "Node Identity", false, goBack, &mgr, group);

    lv_obj_t* scroll = lv_obj_create(root);
    clearChrome(scroll);
    lv_obj_set_size(scroll, layout::kScreenW, layout::kScreenH - layout::kStatusBarH - layout::kHeaderH);
    lv_obj_set_scrollable(scroll, true);
    lv_obj_set_scroll_dir(scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(scroll, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_top(scroll, 4, 0);
    lv_obj_set_style_pad_bottom(scroll, 14, 0);
    lv_obj_set_style_pad_left(scroll, 10, 0);
    lv_obj_set_style_pad_right(scroll, 10, 0);
    lv_obj_set_flex_flow(scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(scroll, 8, 0);

    // Editable Node Name Card
    lv_obj_t* nameCard = createGroupedList(scroll, 300);
    lv_obj_set_style_pad_all(nameCard, 10, 0);
    lv_obj_set_style_pad_row(nameCard, 8, 0);

    nameTa_ = createInputField(nameCard, "Broadcast Node Name", "OffGrid-Node", 20, group);
    lv_textarea_set_text(nameTa_, mgr.bsp().settings().nodeName);

    lv_obj_t* saveBtn = lv_button_create(nameCard);
    lv_obj_set_scrollable(saveBtn, false);
    lv_obj_add_style(saveBtn, Theme::primaryBtnStyle(), 0);
    lv_obj_add_style(saveBtn, Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_set_size(saveBtn, LV_PCT(100), 28);
    lv_obj_set_style_radius(saveBtn, 10, 0);
    lv_obj_set_style_outline_color(saveBtn, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(saveBtn, 2, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        saveBtn,
        [](lv_event_t* e) {
          static_cast<NodeIdentityScreen*>(lv_event_get_user_data(e))->saveName();
        },
        LV_EVENT_CLICKED, this);

    lv_obj_t* sLbl = lv_label_create(saveBtn);
    lv_label_set_text(sLbl, "Save Node Name");
    lv_obj_set_style_text_font(sLbl, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(sLbl, lv_color_hex(colors::kOnPrimary), 0);
    lv_obj_center(sLbl);
    lv_obj_set_event_bubble(sLbl, true);
    lv_group_add_obj(group, saveBtn);

    // Read-only Keys & IDs Card
    createSectionHeader(scroll, "KEYS & NODE ID");
    lv_obj_t* keyCard = createGroupedList(scroll, 300);
    const auto& id = mesh_.identity();
    char sh[5]{};
    mesh_.formatShortName(sh);

    char idBuf[24];
    snprintf(idBuf, sizeof(idBuf), "!%08lx (%s)", static_cast<unsigned long>(id.meshtasticNodeId),
             sh);
    ListRowSpec r1{};
    r1.title = "Meshtastic ID";
    r1.value = idBuf;
    r1.monoValue = true;
    r1.rightKind = RowRightKind::ValueOnly;
    r1.showTopDivider = false;
    addListRow(keyCard, r1);

    char xHex[20]{};
    core::crypto::hexEncode(id.x25519Pub, 6, xHex, sizeof(xHex));
    ListRowSpec r2{};
    r2.title = "X25519 PKI";
    r2.value = xHex;
    r2.monoValue = true;
    r2.rightKind = RowRightKind::ValueOnly;
    r2.showTopDivider = true;
    addListRow(keyCard, r2);

    char eHex[20]{};
    core::crypto::hexEncode(id.ed25519Pub, 6, eHex, sizeof(eHex));
    ListRowSpec r3{};
    r3.title = "MeshCore Key";
    r3.value = eHex;
    r3.monoValue = true;
    r3.rightKind = RowRightKind::ValueOnly;
    r3.showTopDivider = true;
    addListRow(keyCard, r3);

    // Announce Now button
    lv_obj_t* annBtn = lv_button_create(scroll);
    lv_obj_set_scrollable(annBtn, false);
    lv_obj_add_style(annBtn, Theme::primaryBtnStyle(), 0);
    lv_obj_add_style(annBtn, Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_set_size(annBtn, 300, 30);
    lv_obj_set_style_radius(annBtn, 10, 0);
    lv_obj_set_style_outline_color(annBtn, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(annBtn, 2, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        annBtn,
        [](lv_event_t* e) {
          static_cast<NodeIdentityScreen*>(lv_event_get_user_data(e))->announceNow();
        },
        LV_EVENT_CLICKED, this);

    lv_obj_t* aLbl = lv_label_create(annBtn);
    lv_label_set_text(aLbl, "Broadcast NodeInfo / Advert");
    lv_obj_set_style_text_font(aLbl, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(aLbl, lv_color_hex(colors::kOnPrimary), 0);
    lv_obj_center(aLbl);
    lv_obj_set_event_bubble(aLbl, true);
    lv_group_add_obj(group, annBtn);
  }

 private:
  void saveName() {
    if (nameTa_ == nullptr || mgr_ == nullptr) return;
    const char* txt = lv_textarea_get_text(nameTa_);
    if (txt == nullptr || txt[0] == '\0') {
      mgr_->showToast("Name cannot be blank", ToastTone::Warn);
      return;
    }
    auto& st = mgr_->bsp().settings();
    snprintf(st.nodeName, sizeof(st.nodeName), "%s", txt);
    core::sanitizeSettings(st);
    lv_textarea_set_text(nameTa_, st.nodeName);
    mgr_->persistSettings();
    mgr_->showToast("Node name saved", ToastTone::Success, 1800);
  }

  void announceNow() {
    const core::Error err = mesh_.sendAnnounce();
    if (err == core::Error::Blocked) {
      mgr_->showToast("Listen only: TX blocked", ToastTone::Warn);
    } else if (err == core::Error::NotInitialized) {
      mgr_->showToast("LoRa radio is off", ToastTone::Warn);
    } else if (err != core::Error::Ok) {
      mgr_->showToast("Announce unavailable", ToastTone::Warn);
    } else {
      mgr_->showToast("Node broadcast sent", ToastTone::Success, 1800);
    }
  }

  MeshService& mesh_;
  ScreenManager* mgr_ = nullptr;
  lv_obj_t* nameTa_ = nullptr;
};

}  // namespace

namespace detail {

ui::IScreen* createJoinChannelScreen(MeshService& mesh, radio::RadioService& radio) {
  return new JoinChannelScreen(mesh, radio);
}

ui::IScreen* createNodeIdentityScreen(MeshService& mesh) {
  return new NodeIdentityScreen(mesh);
}

}  // namespace detail

void registerMeshScreens(ui::ScreenManager& mgr, MeshService& mesh, radio::RadioService& radio) {
  gBoundMesh = &mesh;
  gBoundRadio = &radio;

  mgr.registerScreen(core::ScreenId::Messages, []() -> ui::IScreen* {
    return detail::createMessagesScreen(*gBoundMesh, *gBoundRadio);
  });
  mgr.registerScreen(core::ScreenId::Conversation, []() -> ui::IScreen* {
    return detail::createConversationScreen(*gBoundMesh, *gBoundRadio);
  });
  mgr.registerScreen(core::ScreenId::JoinChannel, []() -> ui::IScreen* {
    return detail::createJoinChannelScreen(*gBoundMesh, *gBoundRadio);
  });
  mgr.registerScreen(core::ScreenId::NodeIdentity, []() -> ui::IScreen* {
    return detail::createNodeIdentityScreen(*gBoundMesh);
  });
}

}  // namespace lily::mesh
#endif
