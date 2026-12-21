#if !defined(LILYOS_HEADLESS)
#include "lily/conn/conn_screens.hpp"

#include <Arduino.h>
#include <LittleFS.h>
#include <SD.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include "lily/core/connectivity_types.hpp"
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::conn {

namespace {

audio::AudioService* gFilesAudio = nullptr;
mesh::MeshService* gNotesMesh = nullptr;
mesh::SecureNoteService* gNotesSec = nullptr;

void clearChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_outline_width(obj, 0, 0);
  lv_obj_set_style_shadow_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

void goBack(void* ctx) {
  auto* mgr = static_cast<ui::ScreenManager*>(ctx);
  if (mgr != nullptr) mgr->pop();
}

lv_obj_t* makeMiniPill(lv_obj_t* parent,
                       const char* text,
                       uint32_t bgHex,
                       uint32_t fgHex,
                       lv_event_cb_t cb,
                       void* userData,
                       lv_group_t* group) {
  lv_obj_t* btn = lv_button_create(parent);
  clearChrome(btn);
  lv_obj_set_size(btn, LV_SIZE_CONTENT, 24);
  lv_obj_set_style_radius(btn, 12, 0);
  lv_obj_set_style_bg_color(btn, lv_color_hex(bgHex), 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_left(btn, 9, 0);
  lv_obj_set_style_pad_right(btn, 9, 0);
  lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_add_style(btn, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
  lv_obj_add_style(btn, ui::Theme::pressedStyle(), LV_STATE_PRESSED);

  lv_obj_t* lbl = lv_label_create(btn);
  lv_label_set_text(lbl, text);
  lv_obj_set_style_text_font(lbl, ui::Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(fgHex), 0);
  lv_obj_set_event_bubble(lbl, true);

  if (cb != nullptr) {
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, userData);
  }
  if (group != nullptr) {
    lv_group_add_obj(group, btn);
  }
  return btn;
}

const char* baseNameOf(const char* full) {
  if (full == nullptr) return "";
  const char* slash = std::strrchr(full, '/');
  return slash != nullptr ? (slash + 1) : full;
}

// ============================================================
// 1. FilesScreen (MicroSD / LittleFS Browser, Text Viewer, WAV Player)
// ============================================================

class FilesScreen final : public ui::IScreen {
 public:
  static constexpr size_t kMaxEntries = 48;
  static constexpr size_t kPreviewCap = 4096;

  struct Entry {
    char name[36]{};
    uint32_t size = 0;
    bool isDir = false;
  };

  core::ScreenId id() const override { return core::ScreenId::FilesApp; }
  const char* title() const override { return "Files"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    group_ = group;
    useSd_ = mgr.bsp().storage().sdMounted();
    std::strcpy(curDir_, "/");

    entries_ = static_cast<Entry*>(
        heap_caps_calloc(kMaxEntries, sizeof(Entry), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (entries_ == nullptr) {
      entries_ = static_cast<Entry*>(std::calloc(kMaxEntries, sizeof(Entry)));
    }
    previewBuf_ = static_cast<char*>(
        heap_caps_malloc(kPreviewCap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));

    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    const auto hdr = ui::createAppHeader(root, "Files", false, goBack, &mgr, group);
    fsBtn_ = makeMiniPill(
        hdr.rightSlot, useSd_ ? "SD" : "Flash", ui::colors::kContainer, ui::colors::kOnContainer,
        [](lv_event_t* e) {
          static_cast<FilesScreen*>(lv_event_get_user_data(e))->toggleStorage();
        },
        this, group);

    upHdrBtn_ = makeMiniPill(
        hdr.rightSlot, "Up", ui::colors::kTile, ui::colors::kTextPrimary,
        [](lv_event_t* e) {
          static_cast<FilesScreen*>(lv_event_get_user_data(e))->navigateUp();
        },
        this, group);

    // Path breadcrumb bar
    lv_obj_t* pathBar = lv_obj_create(root);
    clearChrome(pathBar);
    lv_obj_set_size(pathBar, ui::layout::kScreenW, 20);
    lv_obj_set_style_pad_left(pathBar, 12, 0);
    lv_obj_set_style_pad_right(pathBar, 12, 0);
    lv_obj_set_flex_flow(pathBar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pathBar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    pathLbl_ = lv_label_create(pathBar);
    lv_label_set_long_mode(pathLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(pathLbl_, 1);
    lv_obj_set_style_text_font(pathLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(pathLbl_, lv_color_hex(ui::colors::kOnContainer), 0);

    countLbl_ = lv_label_create(pathBar);
    lv_obj_set_style_text_font(countLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(countLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    // Scrollable body
    body_ = lv_obj_create(root);
    clearChrome(body_);
    lv_obj_set_size(body_, ui::layout::kScreenW, 166);
    lv_obj_set_scrollable(body_, true);
    lv_obj_set_scroll_dir(body_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_left(body_, 10, 0);
    lv_obj_set_style_pad_right(body_, 10, 0);
    lv_obj_set_style_pad_top(body_, 2, 0);
    lv_obj_set_style_pad_bottom(body_, 14, 0);
    lv_obj_set_flex_flow(body_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body_, 6, 0);

    // Inline file viewer / inspector card (hidden until a file is tapped)
    viewCard_ = lv_obj_create(body_);
    clearChrome(viewCard_);
    lv_obj_set_width(viewCard_, 300);
    lv_obj_set_height(viewCard_, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(viewCard_, 12, 0);
    lv_obj_set_style_bg_color(viewCard_, lv_color_hex(0x142228U), 0);
    lv_obj_set_style_bg_opa(viewCard_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(viewCard_, 1, 0);
    lv_obj_set_style_border_color(viewCard_, lv_color_hex(ui::colors::kPrimary), 0);
    lv_obj_set_style_pad_all(viewCard_, 9, 0);
    lv_obj_set_flex_flow(viewCard_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(viewCard_, 6, 0);
    lv_obj_set_hidden(viewCard_, true);

    lv_obj_t* vHdr = lv_obj_create(viewCard_);
    clearChrome(vHdr);
    lv_obj_set_size(vHdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(vHdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vHdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    viewTitleLbl_ = lv_label_create(vHdr);
    lv_label_set_long_mode(viewTitleLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(viewTitleLbl_, 1);
    lv_obj_set_style_text_font(viewTitleLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(viewTitleLbl_, lv_color_hex(ui::colors::kOnContainer), 0);

    viewSizeLbl_ = lv_label_create(vHdr);
    lv_obj_set_style_text_font(viewSizeLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(viewSizeLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    viewContentLbl_ = lv_label_create(viewCard_);
    lv_label_set_long_mode(viewContentLbl_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(viewContentLbl_, LV_PCT(100));
    lv_obj_set_style_text_font(viewContentLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(viewContentLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    lv_obj_t* vBtns = lv_obj_create(viewCard_);
    clearChrome(vBtns);
    lv_obj_set_size(vBtns, LV_PCT(100), 26);
    lv_obj_set_flex_flow(vBtns, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vBtns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(vBtns, 6, 0);

    viewPlayBtn_ = makeMiniPill(
        vBtns, "Play", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](lv_event_t* e) {
          static_cast<FilesScreen*>(lv_event_get_user_data(e))->toggleWavPlayback();
        },
        this, group);

    viewDelBtn_ = makeMiniPill(
        vBtns, "Delete", 0x3B1A24U, 0xFF90ACU,
        [](lv_event_t* e) {
          static_cast<FilesScreen*>(lv_event_get_user_data(e))->onDeleteSelectedFile();
        },
        this, group);

    makeMiniPill(
        vBtns, "Close", ui::colors::kTile, ui::colors::kTextPrimary,
        [](lv_event_t* e) {
          static_cast<FilesScreen*>(lv_event_get_user_data(e))->closeViewer();
        },
        this, group);

    listCard_ = ui::createGroupedList(body_, 300);
    scanAndRender();
  }

  void onShow(ui::ScreenManager&) override { scanAndRender(); }

  void onDestroy() override {
    if (entries_ != nullptr) {
      heap_caps_free(entries_);
      entries_ = nullptr;
    }
    if (previewBuf_ != nullptr) {
      heap_caps_free(previewBuf_);
      previewBuf_ = nullptr;
    }
  }

  bool onShortcutKey(char ch, ui::ScreenManager&) override {
    if (ch == 'u' || ch == 'U' || ch == '\b') {
      if (viewerOpen_) {
        closeViewer();
      } else {
        navigateUp();
      }
      return true;
    }
    return false;
  }

 private:
  void toggleStorage() {
    if (mgr_ == nullptr) return;
    if (!useSd_ && !mgr_->bsp().storage().sdMounted()) {
      mgr_->showToast("No MicroSD card mounted", ui::ToastTone::Warn, 1600);
      return;
    }
    useSd_ = !useSd_;
    std::strcpy(curDir_, "/");
    closeViewer();
    scanAndRender();
  }

  void navigateUp() {
    if (std::strcmp(curDir_, "/") == 0) return;
    char parent[96]{};
    core::conn::parentDirPath(curDir_, parent, sizeof(parent));
    snprintf(curDir_, sizeof(curDir_), "%s", parent);
    closeViewer();
    scanAndRender();
  }

  void closeViewer() {
    viewerOpen_ = false;
    delConfirm_ = false;
    selectedPath_[0] = '\0';
    if (viewCard_ != nullptr) {
      lv_obj_set_hidden(viewCard_, true);
    }
  }

  void toggleWavPlayback() {
    if (gFilesAudio == nullptr || selectedPath_[0] == '\0' || mgr_ == nullptr) return;
    if (!useSd_) {
      mgr_->showToast("WAV playback requires MicroSD", ui::ToastTone::Warn, 1600);
      return;
    }
    if (gFilesAudio->isPlaying()) {
      gFilesAudio->stopPlayback();
      mgr_->showToast("Playback stopped", ui::ToastTone::Info, 1200);
    } else {
      const auto err = gFilesAudio->playWavFile(selectedPath_);
      if (err == core::Error::Ok) {
        mgr_->showToast("Playing audio...", ui::ToastTone::Success, 1600);
      } else {
        mgr_->showToast("Cannot play WAV file", ui::ToastTone::Warn, 1800);
      }
    }
  }

  void onDeleteSelectedFile() {
    if (mgr_ == nullptr || selectedPath_[0] == '\0') return;
    if (!delConfirm_) {
      delConfirm_ = true;
      if (viewDelBtn_ != nullptr) {
        lv_obj_t* lbl = lv_obj_get_child(viewDelBtn_, 0);
        if (lbl != nullptr) lv_label_set_text(lbl, "Confirm?");
      }
      mgr_->showToast("Tap Confirm to delete file", ui::ToastTone::Warn, 2200);
      return;
    }

    bool ok = false;
    if (useSd_) {
      bsp::SpiGuard guard(mgr_->bsp().spi(), 300);
      if (guard.acquired()) {
        ok = SD.remove(selectedPath_);
      }
    } else {
      ok = LittleFS.remove(selectedPath_);
    }

    if (ok) {
      mgr_->showToast("File deleted", ui::ToastTone::Info, 1500);
      closeViewer();
      scanAndRender();
    } else {
      mgr_->showToast("Delete failed", ui::ToastTone::Alert, 1800);
    }
  }

  void openFileViewer(const Entry& e) {
    if (mgr_ == nullptr || viewCard_ == nullptr) return;
    if (!core::conn::joinSafePath(curDir_, e.name, selectedPath_, sizeof(selectedPath_))) return;

    viewerOpen_ = true;
    delConfirm_ = false;
    if (viewDelBtn_ != nullptr) {
      lv_obj_t* lbl = lv_obj_get_child(viewDelBtn_, 0);
      if (lbl != nullptr) lv_label_set_text(lbl, "Delete");
    }

    lv_label_set_text(viewTitleLbl_, e.name);
    char szBuf[20]{};
    core::conn::formatByteSize(e.size, szBuf, sizeof(szBuf));
    lv_label_set_text(viewSizeLbl_, szBuf);

    const bool isWav = core::conn::isWavExt(e.name);
    const bool isTxt = core::conn::isTextViewableExt(e.name);
    lv_obj_set_hidden(viewPlayBtn_, !(isWav && useSd_));

    if (isWav) {
      lv_label_set_text(viewContentLbl_, "WAV audio file · Tap Play to listen on speaker.");
      if (useSd_ && gFilesAudio != nullptr) {
        gFilesAudio->playWavFile(selectedPath_);
      }
    } else if (isTxt && previewBuf_ != nullptr) {
      size_t got = 0;
      if (useSd_) {
        bsp::SpiGuard guard(mgr_->bsp().spi(), 300);
        if (guard.acquired()) {
          File f = SD.open(selectedPath_, FILE_READ);
          if (f && !f.isDirectory()) {
            got = f.read(reinterpret_cast<uint8_t*>(previewBuf_), kPreviewCap - 1);
            f.close();
          }
        }
      } else {
        File f = LittleFS.open(selectedPath_, FILE_READ);
        if (f && !f.isDirectory()) {
          got = f.read(reinterpret_cast<uint8_t*>(previewBuf_), kPreviewCap - 1);
          f.close();
        }
      }
      // Sanitize control bytes for LVGL display
      for (size_t i = 0; i < got; ++i) {
        const unsigned char c = static_cast<unsigned char>(previewBuf_[i]);
        if (c != '\n' && c != '\r' && c != '\t' && (c < 0x20 || c > 0x7E)) {
          previewBuf_[i] = '.';
        }
      }
      previewBuf_[got] = '\0';
      lv_label_set_text(viewContentLbl_, got > 0 ? previewBuf_ : "(empty file)");
    } else {
      char info[136];
      snprintf(info, sizeof(info), "Binary file\nPath: %.80s\nSize: %s", selectedPath_, szBuf);
      lv_label_set_text(viewContentLbl_, info);
    }

    lv_obj_set_hidden(viewCard_, false);
    lv_obj_scroll_to_y(body_, 0, LV_ANIM_ON);
  }

  void scanDirectory() {
    entryCount_ = 0;
    if (mgr_ == nullptr || entries_ == nullptr) return;

    auto readDir = [&](fs::FS& fsRef) {
      File dir = fsRef.open(curDir_);
      if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        return;
      }
      File f = dir.openNextFile();
      while (f && entryCount_ < kMaxEntries) {
        const char* base = baseNameOf(f.name());
        if (base[0] != '\0' && base[0] != '.') {
          auto& e = entries_[entryCount_++];
          snprintf(e.name, sizeof(e.name), "%s", base);
          e.isDir = f.isDirectory();
          e.size = e.isDir ? 0U : static_cast<uint32_t>(f.size());
        }
        f.close();
        f = dir.openNextFile();
      }
      dir.close();
    };

    if (useSd_) {
      if (!mgr_->bsp().storage().sdMounted()) return;
      bsp::SpiGuard guard(mgr_->bsp().spi(), 400);
      if (guard.acquired()) {
        readDir(SD);
      }
    } else {
      readDir(LittleFS);
    }

    std::sort(entries_, entries_ + entryCount_, [](const Entry& a, const Entry& b) {
      if (a.isDir != b.isDir) return a.isDir;
      return strcasecmp(a.name, b.name) < 0;
    });
  }

  void scanAndRender() {
    scanDirectory();
    if (fsBtn_ != nullptr) {
      lv_obj_t* lbl = lv_obj_get_child(fsBtn_, 0);
      if (lbl != nullptr) lv_label_set_text(lbl, useSd_ ? "SD" : "Flash");
    }
    if (upHdrBtn_ != nullptr) {
      lv_obj_set_hidden(upHdrBtn_, std::strcmp(curDir_, "/") == 0);
    }
    if (pathLbl_ != nullptr) {
      char pbuf[108];
      snprintf(pbuf, sizeof(pbuf), "%s:%s", useSd_ ? "SD" : "LFS", curDir_);
      lv_label_set_text(pathLbl_, pbuf);
    }
    if (countLbl_ != nullptr) {
      char cbuf[20];
      snprintf(cbuf, sizeof(cbuf), "%u item%s", static_cast<unsigned>(entryCount_),
               entryCount_ == 1 ? "" : "s");
      lv_label_set_text(countLbl_, cbuf);
    }

    if (listCard_ == nullptr) return;
    lv_obj_clean(listCard_);

    const bool atRoot = (std::strcmp(curDir_, "/") == 0);
    if (!atRoot) {
      ui::ListRowSpec upRow{};
      upRow.title = "..";
      upRow.subtitle = "Parent folder";
      upRow.icon = &lily_icon_folder;
      upRow.hue = ui::colors::kHueSystem;
      upRow.rightKind = ui::RowRightKind::None;
      upRow.showTopDivider = false;
      upRow.onClick = [](void* ctx) { static_cast<FilesScreen*>(ctx)->navigateUp(); };
      upRow.ctx = this;
      ui::addListRow(listCard_, upRow, group_);
    }

    if (entryCount_ == 0) {
      lv_obj_t* emptyRow = lv_obj_create(listCard_);
      clearChrome(emptyRow);
      lv_obj_set_size(emptyRow, LV_PCT(100), 42);
      lv_obj_set_flex_flow(emptyRow, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(emptyRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                            LV_FLEX_ALIGN_CENTER);
      lv_obj_t* lbl = lv_label_create(emptyRow);
      lv_label_set_text(lbl, (useSd_ && !mgr_->bsp().storage().sdMounted())
                                 ? "No MicroSD card mounted"
                                 : "Folder is empty");
      lv_obj_set_style_text_font(lbl, ui::Theme::fontSecondary11(), 0);
      lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kTextSecondary), 0);
      return;
    }

    for (size_t i = 0; i < entryCount_; ++i) {
      const auto& e = entries_[i];
      char szBuf[20]{};
      if (!e.isDir) {
        core::conn::formatByteSize(e.size, szBuf, sizeof(szBuf));
      }

      ui::ListRowSpec spec{};
      spec.title = e.name;
      spec.value = e.isDir ? nullptr : szBuf;
      spec.monoValue = !e.isDir;
      if (e.isDir) {
        spec.icon = &lily_icon_folder;
        spec.hue = ui::colors::kHueDisplay;
        spec.rightKind = ui::RowRightKind::Chevron;
      } else if (core::conn::isWavExt(e.name)) {
        spec.icon = &lily_icon_sound;
        spec.hue = ui::colors::kHueSound;
        spec.rightKind = ui::RowRightKind::ValueOnly;
      } else {
        spec.icon = &lily_icon_note;
        spec.hue = ui::colors::kHueSystem;
        spec.rightKind = ui::RowRightKind::ValueOnly;
      }
      spec.showTopDivider = !atRoot || (i > 0);
      const auto parts = ui::addListRow(listCard_, spec, group_);
      lv_obj_set_user_data(parts.row, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
      lv_obj_add_event_cb(parts.row, onEntryClick, LV_EVENT_CLICKED, this);
    }
  }

  static void onEntryClick(lv_event_t* ev) {
    auto* self = static_cast<FilesScreen*>(lv_event_get_user_data(ev));
    lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_current_target(ev));
    if (self == nullptr || row == nullptr || self->entries_ == nullptr) return;
    const size_t idx =
        static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(row)));
    if (idx >= self->entryCount_) return;
    const auto& e = self->entries_[idx];
    if (e.isDir) {
      char next[96]{};
      if (core::conn::joinSafePath(self->curDir_, e.name, next, sizeof(next))) {
        snprintf(self->curDir_, sizeof(self->curDir_), "%s", next);
        self->closeViewer();
        self->scanAndRender();
      }
    } else {
      self->openFileViewer(e);
    }
  }

  ui::ScreenManager* mgr_ = nullptr;
  lv_group_t* group_ = nullptr;
  lv_obj_t* fsBtn_ = nullptr;
  lv_obj_t* upHdrBtn_ = nullptr;
  lv_obj_t* pathLbl_ = nullptr;
  lv_obj_t* countLbl_ = nullptr;
  lv_obj_t* body_ = nullptr;
  lv_obj_t* viewCard_ = nullptr;
  lv_obj_t* viewTitleLbl_ = nullptr;
  lv_obj_t* viewSizeLbl_ = nullptr;
  lv_obj_t* viewContentLbl_ = nullptr;
  lv_obj_t* viewPlayBtn_ = nullptr;
  lv_obj_t* viewDelBtn_ = nullptr;
  lv_obj_t* listCard_ = nullptr;

  Entry* entries_ = nullptr;
  size_t entryCount_ = 0;
  char* previewBuf_ = nullptr;
  bool useSd_ = true;
  bool viewerOpen_ = false;
  bool delConfirm_ = false;
  char curDir_[96] = "/";
  char selectedPath_[128]{};
};

// ============================================================
// 2. NotesScreen (Offline /notes/*.txt + LoRa Encrypted Secure Notes Vault)
// ============================================================

class NotesScreen final : public ui::IScreen {
 public:
  static constexpr size_t kMaxNotes = 32;
  static constexpr size_t kMaxNoteBytes = 2048;
  static constexpr size_t kMaxRecipients = 34;  // Sealed Drop + Self + up to 32 mesh peers

  enum class ViewMode : uint8_t {
    LocalList = 0,
    LocalEditor = 1,
    SecureList = 2,
    SecureCompose = 3,
    SecureReader = 4,
  };

  struct NoteEntry {
    char filename[36]{};
    uint32_t size = 0;
  };

  struct RecipOption {
    bool isDrop = false;
    bool isSelf = false;
    core::MeshProtocol proto = core::MeshProtocol::MeshCore;
    uint32_t nodeId = 0;
    char label[28]{};
  };

  core::ScreenId id() const override { return core::ScreenId::NotesApp; }
  const char* title() const override { return "Notes"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    group_ = group;
    useSd_ = mgr.bsp().storage().sdMounted();
    textBuf_ = static_cast<char*>(
        heap_caps_malloc(kMaxNoteBytes + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));

    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    const auto hdr = ui::createAppHeader(root, "Notes", false, onHeaderBack, this, group);
    newBtn_ = makeMiniPill(
        hdr.rightSlot, "New [N]", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->openNewNote();
        },
        this, group);

    secNewBtn_ = makeMiniPill(
        hdr.rightSlot, "+ Drop", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->openSecureCompose("", "");
        },
        this, group);

    sendLocalBtn_ = makeMiniPill(
        hdr.rightSlot, "Send", ui::colors::kHueMessages.bg, ui::colors::kHueMessages.fg,
        [](lv_event_t* e) {
          auto* self = static_cast<NotesScreen*>(lv_event_get_user_data(e));
          if (self != nullptr) {
            self->openSecureCompose(lv_textarea_get_text(self->titleTa_),
                                    lv_textarea_get_text(self->contentTa_));
          }
        },
        this, group);

    saveBtn_ = makeMiniPill(
        hdr.rightSlot, "Save", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->saveCurrentNote();
        },
        this, group);

    secSendBtn_ = makeMiniPill(
        hdr.rightSlot, "Encrypt", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->submitSecureSend();
        },
        this, group);

    listBackBtn_ = makeMiniPill(
        hdr.rightSlot, "List", ui::colors::kTile, ui::colors::kTextPrimary,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->handleInnerBack();
        },
        this, group);

    // ---- Shared Mode Switcher Bar (Local / Secure LoRa Vault) ----
    tabBar_ = lv_obj_create(root);
    clearChrome(tabBar_);
    lv_obj_set_size(tabBar_, ui::layout::kScreenW, 28);
    lv_obj_set_style_pad_left(tabBar_, 10, 0);
    lv_obj_set_style_pad_right(tabBar_, 10, 0);
    lv_obj_set_style_pad_top(tabBar_, 2, 0);
    lv_obj_set_flex_flow(tabBar_, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tabBar_, 6, 0);

    tabLocalBtn_ = makeMiniPill(
        tabBar_, "Local", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->showLocalList();
        },
        this, group);
    lv_obj_set_flex_grow(tabLocalBtn_, 1);

    tabSecureBtn_ = makeMiniPill(
        tabBar_, "Secure LoRa", ui::colors::kTile, ui::colors::kTextSecondary,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->showSecureList();
        },
        this, group);
    lv_obj_set_flex_grow(tabSecureBtn_, 1);

    // ---- 1. Local Notes List View ----
    listBody_ = lv_obj_create(root);
    clearChrome(listBody_);
    lv_obj_set_size(listBody_, ui::layout::kScreenW, 158);
    lv_obj_set_scrollable(listBody_, true);
    lv_obj_set_scroll_dir(listBody_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(listBody_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_left(listBody_, 10, 0);
    lv_obj_set_style_pad_right(listBody_, 10, 0);
    lv_obj_set_style_pad_top(listBody_, 4, 0);
    lv_obj_set_style_pad_bottom(listBody_, 14, 0);
    lv_obj_set_flex_flow(listBody_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(listBody_, 6, 0);

    locLbl_ = lv_label_create(listBody_);
    lv_obj_set_style_text_font(locLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(locLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    notesCard_ = ui::createGroupedList(listBody_, 300);

    // ---- 2. Local Editor View ----
    editBody_ = lv_obj_create(root);
    clearChrome(editBody_);
    lv_obj_set_size(editBody_, ui::layout::kScreenW, 186);
    lv_obj_set_style_pad_left(editBody_, 10, 0);
    lv_obj_set_style_pad_right(editBody_, 10, 0);
    lv_obj_set_style_pad_top(editBody_, 4, 0);
    lv_obj_set_style_pad_bottom(editBody_, 6, 0);
    lv_obj_set_flex_flow(editBody_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(editBody_, 5, 0);

    lv_obj_t* titleRow = lv_obj_create(editBody_);
    clearChrome(titleRow);
    lv_obj_set_size(titleRow, 300, 28);
    lv_obj_set_flex_flow(titleRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(titleRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(titleRow, 6, 0);

    titleTa_ = createStyledInput(titleRow, "Note title", 28, true, group);
    lv_obj_set_height(titleTa_, 28);
    lv_obj_set_flex_grow(titleTa_, 1);

    delNoteBtn_ = makeMiniPill(
        titleRow, "Del", 0x3B1A24U, 0xFF90ACU,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->deleteCurrentNote();
        },
        this, group);

    contentTa_ = createStyledInput(editBody_, "Type your offline note...", kMaxNoteBytes, false, group);
    lv_obj_set_size(contentTa_, 300, 142);

    // ---- 3. Secure Notes Vault List View ----
    secListBody_ = lv_obj_create(root);
    clearChrome(secListBody_);
    lv_obj_set_size(secListBody_, ui::layout::kScreenW, 158);
    lv_obj_set_scrollable(secListBody_, true);
    lv_obj_set_scroll_dir(secListBody_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(secListBody_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_left(secListBody_, 10, 0);
    lv_obj_set_style_pad_right(secListBody_, 10, 0);
    lv_obj_set_style_pad_top(secListBody_, 4, 0);
    lv_obj_set_style_pad_bottom(secListBody_, 14, 0);
    lv_obj_set_flex_flow(secListBody_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(secListBody_, 6, 0);

    secStatusLbl_ = lv_label_create(secListBody_);
    lv_obj_set_width(secStatusLbl_, 300);
    lv_obj_set_style_text_font(secStatusLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(secStatusLbl_, lv_color_hex(ui::colors::kPrimary), 0);

    secVaultCard_ = ui::createGroupedList(secListBody_, 300);

    // ---- 4. Secure Note Compose View ----
    secComposeBody_ = lv_obj_create(root);
    clearChrome(secComposeBody_);
    lv_obj_set_size(secComposeBody_, ui::layout::kScreenW, 186);
    lv_obj_set_scrollable(secComposeBody_, true);
    lv_obj_set_scroll_dir(secComposeBody_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(secComposeBody_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_left(secComposeBody_, 10, 0);
    lv_obj_set_style_pad_right(secComposeBody_, 10, 0);
    lv_obj_set_style_pad_top(secComposeBody_, 4, 0);
    lv_obj_set_style_pad_bottom(secComposeBody_, 12, 0);
    lv_obj_set_flex_flow(secComposeBody_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(secComposeBody_, 5, 0);

    // Recipient + options pills
    lv_obj_t* optRow = lv_obj_create(secComposeBody_);
    clearChrome(optRow);
    lv_obj_set_size(optRow, 300, 26);
    lv_obj_set_flex_flow(optRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(optRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(optRow, 5, 0);

    secRecipBtn_ = makeMiniPill(
        optRow, "To: Drop", ui::colors::kContainer, ui::colors::kOnContainer,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->cycleRecipient();
        },
        this, group);
    lv_obj_set_flex_grow(secRecipBtn_, 1);

    secBurnBtn_ = makeMiniPill(
        optRow, "Burn:ON", 0x3B1A24U, 0xFF90ACU,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->toggleBurnOption();
        },
        this, group);

    secTtlBtn_ = makeMiniPill(
        optRow, "TTL:1h", ui::colors::kTile, ui::colors::kTextPrimary,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->cycleTtlOption();
        },
        this, group);

    secTitleTa_ = createStyledInput(secComposeBody_, "Note title", 32, true, group);
    lv_obj_set_size(secTitleTa_, 300, 26);

    secPassTa_ = createStyledInput(secComposeBody_, "Passphrase (required for Drop)", 48, true, group);
    lv_textarea_set_password_mode(secPassTa_, false);
    lv_obj_set_size(secPassTa_, 300, 26);

    secBodyTa_ =
        createStyledInput(secComposeBody_, "Encrypted LoRa note text...", 1200, false, group);
    lv_obj_set_size(secBodyTa_, 300, 82);

    // ---- 5. Secure Note Unlock & Reader View ----
    secReadBody_ = lv_obj_create(root);
    clearChrome(secReadBody_);
    lv_obj_set_size(secReadBody_, ui::layout::kScreenW, 186);
    lv_obj_set_scrollable(secReadBody_, true);
    lv_obj_set_scroll_dir(secReadBody_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(secReadBody_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_left(secReadBody_, 10, 0);
    lv_obj_set_style_pad_right(secReadBody_, 10, 0);
    lv_obj_set_style_pad_top(secReadBody_, 4, 0);
    lv_obj_set_style_pad_bottom(secReadBody_, 12, 0);
    lv_obj_set_flex_flow(secReadBody_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(secReadBody_, 6, 0);

    secReadBanner_ = lv_obj_create(secReadBody_);
    clearChrome(secReadBanner_);
    lv_obj_set_size(secReadBanner_, 300, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(secReadBanner_, 9, 0);
    lv_obj_set_style_bg_color(secReadBanner_, lv_color_hex(0x3B1A24U), 0);
    lv_obj_set_style_bg_opa(secReadBanner_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(secReadBanner_, 6, 0);
    secReadBannerLbl_ = lv_label_create(secReadBanner_);
    lv_obj_set_width(secReadBannerLbl_, 288);
    lv_label_set_long_mode(secReadBannerLbl_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(secReadBannerLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(secReadBannerLbl_, lv_color_hex(0xFF90ACU), 0);

    // Locked passphrase prompt box
    secUnlockBox_ = lv_obj_create(secReadBody_);
    clearChrome(secUnlockBox_);
    lv_obj_set_size(secUnlockBox_, 300, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(secUnlockBox_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(secUnlockBox_, 6, 0);

    secUnlockHintLbl_ = lv_label_create(secUnlockBox_);
    lv_obj_set_width(secUnlockHintLbl_, 300);
    lv_label_set_long_mode(secUnlockHintLbl_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(secUnlockHintLbl_, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(secUnlockHintLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    secUnlockTa_ = createStyledInput(secUnlockBox_, "Enter passphrase to decrypt...", 48, true, group);
    lv_obj_set_size(secUnlockTa_, 300, 28);

    lv_obj_t* unlockBtns = lv_obj_create(secUnlockBox_);
    clearChrome(unlockBtns);
    lv_obj_set_size(unlockBtns, 300, 26);
    lv_obj_set_flex_flow(unlockBtns, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(unlockBtns, 8, 0);

    makeMiniPill(
        unlockBtns, "Unlock Note", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->tryUnlockCurrentSecureNote();
        },
        this, group);

    makeMiniPill(
        unlockBtns, "Wipe / Delete", 0x3B1A24U, 0xFF90ACU,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->burnCurrentSecureNote();
        },
        this, group);

    // Decrypted plaintext view box
    secPlainBox_ = lv_obj_create(secReadBody_);
    clearChrome(secPlainBox_);
    lv_obj_set_size(secPlainBox_, 300, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(secPlainBox_, 10, 0);
    lv_obj_set_style_bg_color(secPlainBox_, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(secPlainBox_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(secPlainBox_, 9, 0);
    lv_obj_set_flex_flow(secPlainBox_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(secPlainBox_, 4, 0);

    secPlainTitleLbl_ = lv_label_create(secPlainBox_);
    lv_obj_set_width(secPlainTitleLbl_, 282);
    lv_label_set_long_mode(secPlainTitleLbl_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(secPlainTitleLbl_, ui::Theme::fontTitle15(), 0);
    lv_obj_set_style_text_color(secPlainTitleLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    secPlainMetaLbl_ = lv_label_create(secPlainBox_);
    lv_obj_set_width(secPlainMetaLbl_, 282);
    lv_label_set_long_mode(secPlainMetaLbl_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(secPlainMetaLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(secPlainMetaLbl_, lv_color_hex(ui::colors::kPrimary), 0);

    secPlainTextLbl_ = lv_label_create(secPlainBox_);
    lv_obj_set_width(secPlainTextLbl_, 282);
    lv_label_set_long_mode(secPlainTextLbl_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(secPlainTextLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(secPlainTextLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    lv_obj_t* readActRow = lv_obj_create(secPlainBox_);
    clearChrome(readActRow);
    lv_obj_set_size(readActRow, 282, 26);
    lv_obj_set_style_pad_top(readActRow, 4, 0);
    lv_obj_set_flex_flow(readActRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(readActRow, 8, 0);

    secReadCloseBtn_ = makeMiniPill(
        readActRow, "Close & Burn", 0x3B1A24U, 0xFF90ACU,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->leaveSecureReader(true);
        },
        this, group);

    secReadDelBtn_ = makeMiniPill(
        readActRow, "Delete", 0x3B1A24U, 0xFF90ACU,
        [](lv_event_t* e) {
          static_cast<NotesScreen*>(lv_event_get_user_data(e))->burnCurrentSecureNote();
        },
        this, group);

    if (gNotesSec != nullptr && gNotesSec->unreadCount() > 0) {
      showSecureList();
    } else {
      showLocalList();
    }
  }

  void onShow(ui::ScreenManager&) override {
    updateTabBadges();
    if (mode_ == ViewMode::LocalList) {
      scanAndRenderList();
    } else if (mode_ == ViewMode::SecureList) {
      renderSecureList();
    }
  }

  void onHide(ui::ScreenManager&) override {
    if (mode_ == ViewMode::SecureReader) {
      finalizeBurnIfNeeded(false);
    }
  }

  void onTick(uint32_t, ui::ScreenManager&) override {
    if (gNotesSec == nullptr) return;
    const uint32_t rev = gNotesSec->revision();
    if (rev != lastSecRev_) {
      lastSecRev_ = rev;
      updateTabBadges();
      if (mode_ == ViewMode::SecureList) {
        renderSecureList();
      }
    }
  }

  void onDestroy() override {
    finalizeBurnIfNeeded(false);
    if (textBuf_ != nullptr) {
      heap_caps_free(textBuf_);
      textBuf_ = nullptr;
    }
  }

  bool onShortcutKey(char ch, ui::ScreenManager&) override {
    if (mode_ == ViewMode::LocalList && (ch == 'n' || ch == 'N')) {
      openNewNote();
      return true;
    }
    if (mode_ == ViewMode::SecureList && (ch == 'n' || ch == 'N')) {
      openSecureCompose("", "");
      return true;
    }
    return false;
  }

 private:
  static lv_obj_t* createStyledInput(lv_obj_t* parent,
                                     const char* placeholder,
                                     uint32_t maxLen,
                                     bool oneLine,
                                     lv_group_t* group) {
    lv_obj_t* ta = lv_textarea_create(parent);
    lv_textarea_set_one_line(ta, oneLine);
    lv_textarea_set_max_length(ta, maxLen);
    lv_textarea_set_placeholder_text(ta, placeholder);
    lv_obj_set_style_radius(ta, 8, 0);
    lv_obj_set_style_bg_color(ta, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ta, 0, 0);
    lv_obj_set_style_border_width(ta, 1, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_color(ta, lv_color_hex(ui::colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_pad_left(ta, 8, 0);
    lv_obj_set_style_pad_right(ta, 8, 0);
    lv_obj_set_style_pad_top(ta, oneLine ? 5 : 7, 0);
    lv_obj_set_style_pad_bottom(ta, oneLine ? 4 : 7, 0);
    lv_obj_set_style_text_font(ta, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(ui::colors::kTextPrimary), 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(ui::colors::kTextMuted),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    if (group != nullptr) lv_group_add_obj(group, ta);
    return ta;
  }

  static void onHeaderBack(void* ctx) {
    auto* self = static_cast<NotesScreen*>(ctx);
    if (self == nullptr) return;
    if (self->mode_ == ViewMode::LocalList || self->mode_ == ViewMode::SecureList) {
      if (self->mgr_ != nullptr) self->mgr_->pop();
    } else {
      self->handleInnerBack();
    }
  }

  void handleInnerBack() {
    if (mode_ == ViewMode::LocalEditor) {
      showLocalList();
    } else if (mode_ == ViewMode::SecureCompose) {
      showSecureList();
    } else if (mode_ == ViewMode::SecureReader) {
      leaveSecureReader(true);
    }
  }

  void applyModeVisibility(ViewMode m) {
    mode_ = m;
    const bool inList = (m == ViewMode::LocalList || m == ViewMode::SecureList);
    lv_obj_set_hidden(tabBar_, !inList);
    lv_obj_set_hidden(listBody_, m != ViewMode::LocalList);
    lv_obj_set_hidden(editBody_, m != ViewMode::LocalEditor);
    lv_obj_set_hidden(secListBody_, m != ViewMode::SecureList);
    lv_obj_set_hidden(secComposeBody_, m != ViewMode::SecureCompose);
    lv_obj_set_hidden(secReadBody_, m != ViewMode::SecureReader);

    lv_obj_set_hidden(newBtn_, m != ViewMode::LocalList);
    lv_obj_set_hidden(secNewBtn_, m != ViewMode::SecureList || gNotesSec == nullptr);
    lv_obj_set_hidden(sendLocalBtn_, m != ViewMode::LocalEditor || gNotesSec == nullptr);
    lv_obj_set_hidden(saveBtn_, m != ViewMode::LocalEditor);
    lv_obj_set_hidden(secSendBtn_, m != ViewMode::SecureCompose);
    lv_obj_set_hidden(listBackBtn_, inList);

    // Highlight active tab pill
    if (tabLocalBtn_ != nullptr && tabSecureBtn_ != nullptr) {
      const bool locAct = (m == ViewMode::LocalList);
      lv_obj_set_style_bg_color(
          tabLocalBtn_, lv_color_hex(locAct ? ui::colors::kPrimary : ui::colors::kTile), 0);
      lv_obj_t* l1 = lv_obj_get_child(tabLocalBtn_, 0);
      if (l1 != nullptr) {
        lv_obj_set_style_text_color(
            l1, lv_color_hex(locAct ? ui::colors::kOnPrimary : ui::colors::kTextSecondary), 0);
      }
      lv_obj_set_style_bg_color(
          tabSecureBtn_, lv_color_hex(!locAct ? ui::colors::kPrimary : ui::colors::kTile), 0);
      lv_obj_t* l2 = lv_obj_get_child(tabSecureBtn_, 0);
      if (l2 != nullptr) {
        lv_obj_set_style_text_color(
            l2, lv_color_hex(!locAct ? ui::colors::kOnPrimary : ui::colors::kTextSecondary), 0);
      }
    }
    updateTabBadges();
  }

  void updateTabBadges() {
    if (tabSecureBtn_ == nullptr) return;
    lv_obj_t* lbl = lv_obj_get_child(tabSecureBtn_, 0);
    if (lbl == nullptr) return;
    if (gNotesSec == nullptr) {
      lv_label_set_text(lbl, "Secure LoRa");
      return;
    }
    const uint16_t unread = gNotesSec->unreadCount();
    const size_t total = gNotesSec->count();
    char buf[28];
    if (unread > 0) {
      snprintf(buf, sizeof(buf), "Secure (%u new)", static_cast<unsigned>(unread));
    } else if (total > 0) {
      snprintf(buf, sizeof(buf), "Secure (%u)", static_cast<unsigned>(total));
    } else {
      snprintf(buf, sizeof(buf), "Secure LoRa");
    }
    lv_label_set_text(lbl, buf);
  }

  void ensureNotesDir() {
    if (mgr_ == nullptr) return;
    if (useSd_) {
      bsp::SpiGuard guard(mgr_->bsp().spi(), 250);
      if (guard.acquired() && !SD.exists("/notes")) {
        SD.mkdir("/notes");
      }
    } else if (!LittleFS.exists("/notes")) {
      LittleFS.mkdir("/notes");
    }
  }

  void showLocalList() {
    delConfirm_ = false;
    applyModeVisibility(ViewMode::LocalList);
    scanAndRenderList();
  }

  void showEditorMode() {
    delConfirm_ = false;
    applyModeVisibility(ViewMode::LocalEditor);
    lv_obj_set_hidden(delNoteBtn_, activeFilename_[0] == '\0');
    if (delNoteBtn_ != nullptr) {
      lv_obj_t* lbl = lv_obj_get_child(delNoteBtn_, 0);
      if (lbl != nullptr) lv_label_set_text(lbl, "Del");
    }
  }

  void showSecureList() {
    applyModeVisibility(ViewMode::SecureList);
    renderSecureList();
  }

  void rebuildRecipients() {
    recipCount_ = 0;
    {
      auto& r = recips_[recipCount_++];
      r.isDrop = true;
      snprintf(r.label, sizeof(r.label), "Sealed Drop");
    }
    {
      auto& r = recips_[recipCount_++];
      r.isSelf = true;
      snprintf(r.label, sizeof(r.label), "Self (Test)");
    }
    if (gNotesMesh != nullptr) {
      const size_t n = gNotesMesh->peerCount();
      for (size_t i = 0; i < n && recipCount_ < kMaxRecipients; ++i) {
        const auto* p = gNotesMesh->peerAt(i);
        if (p == nullptr || !p->hasPubKey) continue;
        auto& r = recips_[recipCount_++];
        r.proto = p->protocol;
        r.nodeId = p->nodeId;
        const char* nm = p->longName[0] ? p->longName : p->shortName;
        snprintf(r.label, sizeof(r.label), "%.18s [%s]", nm[0] ? nm : "Peer",
                 p->protocol == core::MeshProtocol::MeshCore ? "MC" : "MT");
      }
    }
    if (recipIdx_ >= recipCount_) recipIdx_ = 0;
  }

  void syncComposeOptionLabels() {
    if (secRecipBtn_ != nullptr && recipIdx_ < recipCount_) {
      lv_obj_t* lbl = lv_obj_get_child(secRecipBtn_, 0);
      char buf[34];
      snprintf(buf, sizeof(buf), "To: %.24s", recips_[recipIdx_].label);
      if (lbl != nullptr) lv_label_set_text(lbl, buf);
      if (secPassTa_ != nullptr) {
        lv_textarea_set_placeholder_text(
            secPassTa_, recips_[recipIdx_].isDrop ? "Passphrase (required for Drop)"
                                                  : "Optional extra PIN / passphrase");
      }
    }
    if (secBurnBtn_ != nullptr) {
      lv_obj_set_style_bg_color(
          secBurnBtn_, lv_color_hex(composeBurn_ ? 0x3B1A24U : ui::colors::kTile), 0);
      lv_obj_t* lbl = lv_obj_get_child(secBurnBtn_, 0);
      if (lbl != nullptr) {
        lv_label_set_text(lbl, composeBurn_ ? "Burn:ON" : "Burn:OFF");
        lv_obj_set_style_text_color(
            lbl, lv_color_hex(composeBurn_ ? 0xFF90ACU : ui::colors::kTextSecondary), 0);
      }
    }
    if (secTtlBtn_ != nullptr) {
      static constexpr const char* kTtlLbls[4] = {"TTL:5m", "TTL:1h", "TTL:24h", "TTL:Off"};
      lv_obj_t* lbl = lv_obj_get_child(secTtlBtn_, 0);
      if (lbl != nullptr) lv_label_set_text(lbl, kTtlLbls[composeTtlIdx_ & 3U]);
    }
  }

  void cycleRecipient() {
    if (recipCount_ == 0) return;
    recipIdx_ = (recipIdx_ + 1U) % recipCount_;
    syncComposeOptionLabels();
  }

  void toggleBurnOption() {
    composeBurn_ = !composeBurn_;
    syncComposeOptionLabels();
  }

  void cycleTtlOption() {
    composeTtlIdx_ = (composeTtlIdx_ + 1U) % 4U;
    syncComposeOptionLabels();
  }

  void openSecureCompose(const char* initTitle, const char* initBody) {
    rebuildRecipients();
    composeBurn_ = true;
    composeTtlIdx_ = 1U;  // 1h default
    lv_textarea_set_text(secTitleTa_, (initTitle && initTitle[0]) ? initTitle : "");
    lv_textarea_set_text(secPassTa_, "");
    lv_textarea_set_text(secBodyTa_, (initBody && initBody[0]) ? initBody : "");
    syncComposeOptionLabels();
    applyModeVisibility(ViewMode::SecureCompose);
    if (group_ != nullptr) lv_group_focus_obj(secBodyTa_);
  }

  void submitSecureSend() {
    if (gNotesSec == nullptr || mgr_ == nullptr || recipIdx_ >= recipCount_) return;
    const char* body = lv_textarea_get_text(secBodyTa_);
    if (body == nullptr || body[0] == '\0') {
      mgr_->showToast("Enter note text first", ui::ToastTone::Warn, 1800);
      return;
    }
    const auto& r = recips_[recipIdx_];
    const char* pass = lv_textarea_get_text(secPassTa_);
    if (r.isDrop && (pass == nullptr || pass[0] == '\0')) {
      mgr_->showToast("Sealed Drop needs a passphrase", ui::ToastTone::Warn, 2000);
      if (group_ != nullptr) lv_group_focus_obj(secPassTa_);
      return;
    }

    static constexpr uint32_t kTtlVals[4] = {300U, 3600U, 86400U, 0U};
    mesh::SecureSendRequest req{};
    req.mode = r.isDrop ? core::secnote::KeyMode::SealedDrop : core::secnote::KeyMode::PeerE2EE;
    req.selfTest = r.isSelf;
    req.peerProtocol = r.proto;
    req.peerNodeId = r.nodeId;
    req.peerLabel = r.label;
    req.title = lv_textarea_get_text(secTitleTa_);
    req.body = body;
    req.passphrase = pass;
    req.ttlSec = kTtlVals[composeTtlIdx_ & 3U];
    req.burnAfterRead = composeBurn_;
    req.transmitOverLora = !r.isSelf;

    uint32_t noteId = 0;
    const auto err = gNotesSec->sendNote(req, &noteId);
    // Clear sensitive inputs immediately after sealing!
    lv_textarea_set_text(secPassTa_, "");
    if (err == core::Error::Ok) {
      lv_textarea_set_text(secBodyTa_, "");
      lv_textarea_set_text(secTitleTa_, "");
      char msg[56];
      snprintf(msg, sizeof(msg), r.isSelf ? "Sealed self-test #%04X" : "Encrypting & sending #%04X",
               static_cast<unsigned>(noteId & 0xFFFFU));
      mgr_->showToast(msg, ui::ToastTone::Success, 2200);
      showSecureList();
    } else if (err == core::Error::BusBusy) {
      mgr_->showToast("LoRa transfer already in progress", ui::ToastTone::Warn, 2000);
    } else if (err == core::Error::Unsupported) {
      mgr_->showToast("Listen-Only mode blocks TX", ui::ToastTone::Warn, 2000);
    } else {
      mgr_->showToast("Could not encrypt/send note", ui::ToastTone::Alert, 2000);
    }
  }

  void renderSecureList() {
    if (gNotesSec == nullptr) return;
    lastSecRev_ = gNotesSec->revision();
    updateTabBadges();

    const auto tx = gNotesSec->txProgress();
    const auto rx = gNotesSec->rxProgress();
    char sbuf[84];
    if (tx.active) {
      snprintf(sbuf, sizeof(sbuf), "TX #%04X · %u/%u chunks (%s)...",
               static_cast<unsigned>(tx.noteId & 0xFFFFU), static_cast<unsigned>(tx.sentChunks),
               static_cast<unsigned>(tx.totalChunks), mesh::secureTransportTag(tx.transport));
    } else if (rx.active) {
      snprintf(sbuf, sizeof(sbuf), "RX #%04X · %u/%u chunks (%s)...",
               static_cast<unsigned>(rx.noteId & 0xFFFFU), static_cast<unsigned>(rx.receivedChunks),
               static_cast<unsigned>(rx.totalChunks), mesh::secureTransportTag(rx.transport));
    } else {
      snprintf(sbuf, sizeof(sbuf), "LoRa Vault · %s active · %u stored",
               mesh::secureTransportName(gNotesSec->activeTransport()),
               static_cast<unsigned>(gNotesSec->count()));
    }
    lv_label_set_text(secStatusLbl_, sbuf);

    lv_obj_clean(secVaultCard_);
    const size_t n = gNotesSec->count();
    if (n == 0) {
      lv_obj_t* row = lv_obj_create(secVaultCard_);
      clearChrome(row);
      lv_obj_set_size(row, LV_PCT(100), 54);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_t* lbl = lv_label_create(row);
      lv_label_set_text(lbl, "No secure notes yet · Tap + Drop to send");
      lv_obj_set_style_text_font(lbl, ui::Theme::fontSecondary11(), 0);
      lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kTextSecondary), 0);
      return;
    }

    const uint32_t nowMs = millis();
    for (size_t i = 0; i < n; ++i) {
      const auto* e = gNotesSec->entryAt(i);
      if (e == nullptr) continue;

      char titleBuf[36]{};
      if (e->outgoing) {
        snprintf(titleBuf, sizeof(titleBuf), "To: %.24s",
                 e->peerLabel[0] ? e->peerLabel : "Peer");
      } else {
        snprintf(titleBuf, sizeof(titleBuf), "%s%s", e->unread ? "* " : "",
                 e->isSealedDrop() ? "Sealed Drop" : "Encrypted Note");
      }

      char subBuf[56]{};
      char ttlTag[14]{};
      if (e->ttlSec > 0) {
        const uint32_t rem = gNotesSec->remainingTtlSec(*e, nowMs);
        if (rem >= 3600U) {
          snprintf(ttlTag, sizeof(ttlTag), " %luh", static_cast<unsigned long>((rem + 3599U) / 3600U));
        } else {
          snprintf(ttlTag, sizeof(ttlTag), " %lum", static_cast<unsigned long>((rem + 59U) / 60U));
        }
      }

      if (e->outgoing) {
        const char* st = (e->txState == mesh::SecureTxState::Delivered)
                             ? "Delivered"
                             : ((e->txState == mesh::SecureTxState::Sending) ? "Sending" : "Sent");
        snprintf(subBuf, sizeof(subBuf), "%s · %uch · %s%s%s", st,
                 static_cast<unsigned>(e->totalChunks), mesh::secureTransportTag(e->transport),
                 e->isBurnAfterRead() ? " · Burn" : "", ttlTag);
      } else {
        snprintf(subBuf, sizeof(subBuf), "%s%s%s · %s",
                 e->isBurnAfterRead() ? "Burn" : "Vault",
                 e->needsPassphrase() ? " · PIN" : "", ttlTag,
                 mesh::secureTransportTag(e->transport));
      }

      char idTag[10];
      snprintf(idTag, sizeof(idTag), "#%04X", static_cast<unsigned>(e->noteId & 0xFFFFU));

      ui::ListRowSpec spec{};
      spec.title = titleBuf;
      spec.subtitle = subBuf;
      spec.value = idTag;
      spec.monoValue = true;
      spec.icon = &lily_icon_note;
      spec.hue = e->isBurnAfterRead() ? ui::colors::kHueRadio : ui::colors::kHueMessages;
      spec.rightKind = ui::RowRightKind::ValueChevron;
      spec.showTopDivider = (i > 0);
      const auto parts = ui::addListRow(secVaultCard_, spec, group_);
      lv_obj_set_user_data(parts.row, reinterpret_cast<void*>(static_cast<uintptr_t>(e->noteId)));
      lv_obj_add_event_cb(
          parts.row,
          [](lv_event_t* ev) {
            auto* self = static_cast<NotesScreen*>(lv_event_get_user_data(ev));
            lv_obj_t* r = static_cast<lv_obj_t*>(lv_event_get_current_target(ev));
            const uint32_t nid =
                static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(r)));
            if (self != nullptr && nid != 0) self->openSecureReader(nid);
          },
          LV_EVENT_CLICKED, this);
    }
  }

  void openSecureReader(uint32_t noteId) {
    if (gNotesSec == nullptr || mgr_ == nullptr) return;
    const auto* e = gNotesSec->findById(noteId);
    if (e == nullptr) {
      mgr_->showToast("Note expired or burned", ui::ToastTone::Warn, 1800);
      showSecureList();
      return;
    }

    readerNoteId_ = noteId;
    readerUnlocked_ = false;
    readerBurnOnClose_ = false;
    gNotesSec->clearOpenScratch();
    lv_textarea_set_text(secUnlockTa_, "");
    applyModeVisibility(ViewMode::SecureReader);

    if (e->outgoing && !e->isSealedDrop()) {
      // Forward-secret outgoing PeerE2EE notes cannot be decrypted by sender (ephemeral key wiped)
      lv_obj_set_hidden(secReadBanner_, false);
      lv_label_set_text(secReadBannerLbl_, "Forward-secret sent note (ephemeral key wiped)");
      lv_obj_set_hidden(secUnlockBox_, true);
      lv_obj_set_hidden(secPlainBox_, false);
      char tbuf[40];
      snprintf(tbuf, sizeof(tbuf), "Sent to %.24s", e->peerLabel[0] ? e->peerLabel : "Peer");
      lv_label_set_text(secPlainTitleLbl_, tbuf);
      char mbuf[80];
      snprintf(mbuf, sizeof(mbuf), "ID #%08lX · %s · %u chunks · %s",
               static_cast<unsigned long>(e->noteId), mesh::secureTransportName(e->transport),
               static_cast<unsigned>(e->totalChunks),
               e->txState == mesh::SecureTxState::Delivered ? "Delivered" : "Transmitted");
      lv_label_set_text(secPlainMetaLbl_, mbuf);
      lv_label_set_text(
          secPlainTextLbl_,
          "Encrypted with a one-time X25519 key for the recipient. Plaintext is not stored on this device.");
      lv_obj_set_hidden(secReadCloseBtn_, true);
      lv_obj_set_hidden(secReadDelBtn_, false);
      return;
    }

    if (e->needsPassphrase()) {
      lv_obj_set_hidden(secReadBanner_, !e->isBurnAfterRead());
      if (e->isBurnAfterRead()) {
        lv_label_set_text(secReadBannerLbl_, "BURN-AFTER-READ · Wipes permanently after closing");
      }
      char hbuf[80];
      snprintf(hbuf, sizeof(hbuf), "%s #%04X · Enter passphrase to unlock",
               e->isSealedDrop() ? "Sealed Drop" : "Locked Note",
               static_cast<unsigned>(e->noteId & 0xFFFFU));
      lv_label_set_text(secUnlockHintLbl_, hbuf);
      lv_obj_set_hidden(secUnlockBox_, false);
      lv_obj_set_hidden(secPlainBox_, true);
      if (group_ != nullptr) lv_group_focus_obj(secUnlockTa_);
    } else {
      // Auto-decrypt using our device X25519/Ed25519 identity key!
      tryUnlockCurrentSecureNote();
    }
  }

  void tryUnlockCurrentSecureNote() {
    if (gNotesSec == nullptr || mgr_ == nullptr || readerNoteId_ == 0) return;
    const auto* e = gNotesSec->findById(readerNoteId_);
    if (e == nullptr) {
      mgr_->showToast("Note expired", ui::ToastTone::Warn, 1800);
      showSecureList();
      return;
    }
    const char* pass = lv_textarea_get_text(secUnlockTa_);
    auto& opened = gNotesSec->openScratch();
    const auto err = gNotesSec->openNote(readerNoteId_, pass, opened, false);
    lv_textarea_set_text(secUnlockTa_, "");
    if (err != core::Error::Ok) {
      mgr_->showToast("Wrong passphrase or tampered note", ui::ToastTone::Alert, 2200);
      return;
    }

    readerUnlocked_ = true;
    readerBurnOnClose_ = opened.header.isBurnAfterRead();

    lv_obj_set_hidden(secUnlockBox_, true);
    lv_obj_set_hidden(secPlainBox_, false);
    lv_obj_set_hidden(secReadBanner_, !readerBurnOnClose_);
    if (readerBurnOnClose_) {
      lv_label_set_text(secReadBannerLbl_,
                        "BURN-AFTER-READ · Plaintext in RAM only, wipes on close");
    }

    lv_label_set_text(secPlainTitleLbl_, opened.title[0] ? opened.title : "Secure Note");
    char mbuf[88];
    snprintf(mbuf, sizeof(mbuf), "%s%s · %s",
             opened.signatureValid ? "Verified · " : (opened.signaturePresent ? "Bad Sig · " : ""),
             opened.senderName[0] ? opened.senderName : "Anonymous",
             mesh::secureTransportName(e->transport));
    lv_label_set_text(secPlainMetaLbl_, mbuf);
    lv_label_set_text(secPlainTextLbl_, opened.body);

    lv_obj_set_hidden(secReadCloseBtn_, !readerBurnOnClose_);
    lv_obj_set_hidden(secReadDelBtn_, readerBurnOnClose_);
  }

  void finalizeBurnIfNeeded(bool showToast) {
    if (gNotesSec == nullptr) return;
    gNotesSec->clearOpenScratch();
    if (secPlainTextLbl_ != nullptr) lv_label_set_text(secPlainTextLbl_, "");
    if (secPlainTitleLbl_ != nullptr) lv_label_set_text(secPlainTitleLbl_, "");
    if (readerUnlocked_ && readerBurnOnClose_ && readerNoteId_ != 0) {
      const uint32_t bid = readerNoteId_;
      readerUnlocked_ = false;
      readerBurnOnClose_ = false;
      readerNoteId_ = 0;
      gNotesSec->burnNote(bid);
      if (showToast && mgr_ != nullptr) {
        mgr_->showToast("Note burned & wiped", ui::ToastTone::Info, 1800);
      }
    } else {
      readerUnlocked_ = false;
      readerBurnOnClose_ = false;
      readerNoteId_ = 0;
    }
  }

  void leaveSecureReader(bool showToast) {
    finalizeBurnIfNeeded(showToast);
    showSecureList();
  }

  void burnCurrentSecureNote() {
    if (gNotesSec == nullptr || readerNoteId_ == 0) return;
    const uint32_t nid = readerNoteId_;
    readerUnlocked_ = false;
    readerBurnOnClose_ = false;
    readerNoteId_ = 0;
    gNotesSec->burnNote(nid);
    if (secPlainTextLbl_ != nullptr) lv_label_set_text(secPlainTextLbl_, "");
    if (mgr_ != nullptr) mgr_->showToast("Secure note wiped", ui::ToastTone::Info, 1600);
    showSecureList();
  }

  void openNewNote() {
    activeFilename_[0] = '\0';
    char defTitle[20];
    snprintf(defTitle, sizeof(defTitle), "note_%u", static_cast<unsigned>(noteCount_ + 1U));
    lv_textarea_set_text(titleTa_, defTitle);
    lv_textarea_set_text(contentTa_, "");
    showEditorMode();
    if (group_ != nullptr) lv_group_focus_obj(contentTa_);
  }

  void openExistingNote(const char* filename) {
    if (mgr_ == nullptr || filename == nullptr || textBuf_ == nullptr) return;
    char path[72]{};
    if (!core::conn::joinSafePath("/notes", filename, path, sizeof(path))) return;

    size_t got = 0;
    if (useSd_) {
      bsp::SpiGuard guard(mgr_->bsp().spi(), 300);
      if (guard.acquired()) {
        File f = SD.open(path, FILE_READ);
        if (f && !f.isDirectory()) {
          got = f.read(reinterpret_cast<uint8_t*>(textBuf_), kMaxNoteBytes);
          f.close();
        }
      }
    } else {
      File f = LittleFS.open(path, FILE_READ);
      if (f && !f.isDirectory()) {
        got = f.read(reinterpret_cast<uint8_t*>(textBuf_), kMaxNoteBytes);
        f.close();
      }
    }
    textBuf_[got] = '\0';
    snprintf(activeFilename_, sizeof(activeFilename_), "%s", filename);

    // Strip .txt extension for clean title display
    char titleDisp[36]{};
    snprintf(titleDisp, sizeof(titleDisp), "%s", filename);
    const size_t tlen = std::strlen(titleDisp);
    if (tlen > 4 && strcasecmp(titleDisp + tlen - 4, ".txt") == 0) {
      titleDisp[tlen - 4] = '\0';
    }
    lv_textarea_set_text(titleTa_, titleDisp);
    lv_textarea_set_text(contentTa_, textBuf_);
    showEditorMode();
    if (group_ != nullptr) lv_group_focus_obj(contentTa_);
  }

  void saveCurrentNote() {
    if (mgr_ == nullptr) return;
    ensureNotesDir();

    char cleanName[36]{};
    core::conn::sanitizeNoteFilename(lv_textarea_get_text(titleTa_), cleanName, sizeof(cleanName));
    char path[72]{};
    if (!core::conn::joinSafePath("/notes", cleanName, path, sizeof(path))) return;

    const char* body = lv_textarea_get_text(contentTa_);
    const size_t len = body != nullptr ? std::strlen(body) : 0;

    bool ok = false;
    if (useSd_) {
      bsp::SpiGuard guard(mgr_->bsp().spi(), 350);
      if (guard.acquired()) {
        if (activeFilename_[0] != '\0' && std::strcmp(activeFilename_, cleanName) != 0) {
          char oldPath[72]{};
          if (core::conn::joinSafePath("/notes", activeFilename_, oldPath, sizeof(oldPath))) {
            SD.remove(oldPath);
          }
        }
        File f = SD.open(path, FILE_WRITE);
        if (f) {
          const size_t w = len > 0 ? f.write(reinterpret_cast<const uint8_t*>(body), len) : 0;
          f.close();
          ok = (w == len);
        }
      }
    } else {
      if (activeFilename_[0] != '\0' && std::strcmp(activeFilename_, cleanName) != 0) {
        char oldPath[72]{};
        if (core::conn::joinSafePath("/notes", activeFilename_, oldPath, sizeof(oldPath))) {
          LittleFS.remove(oldPath);
        }
      }
      File f = LittleFS.open(path, FILE_WRITE);
      if (f) {
        const size_t w = len > 0 ? f.write(reinterpret_cast<const uint8_t*>(body), len) : 0;
        f.close();
        ok = (w == len);
      }
    }

    if (ok) {
      snprintf(activeFilename_, sizeof(activeFilename_), "%s", cleanName);
      lv_obj_set_hidden(delNoteBtn_, false);
      char msg[52];
      snprintf(msg, sizeof(msg), "Saved %s", cleanName);
      mgr_->showToast(msg, ui::ToastTone::Success, 1600);
    } else {
      mgr_->showToast("Failed to save note", ui::ToastTone::Alert, 1800);
    }
  }

  void deleteCurrentNote() {
    if (mgr_ == nullptr || activeFilename_[0] == '\0') return;
    if (!delConfirm_) {
      delConfirm_ = true;
      lv_obj_t* lbl = lv_obj_get_child(delNoteBtn_, 0);
      if (lbl != nullptr) lv_label_set_text(lbl, "Sure?");
      mgr_->showToast("Tap Sure? to delete note", ui::ToastTone::Warn, 2000);
      return;
    }

    char path[72]{};
    if (!core::conn::joinSafePath("/notes", activeFilename_, path, sizeof(path))) return;
    bool ok = false;
    if (useSd_) {
      bsp::SpiGuard guard(mgr_->bsp().spi(), 300);
      if (guard.acquired()) ok = SD.remove(path);
    } else {
      ok = LittleFS.remove(path);
    }
    if (ok) {
      activeFilename_[0] = '\0';
      mgr_->showToast("Note deleted", ui::ToastTone::Info, 1500);
      showLocalList();
    } else {
      mgr_->showToast("Delete failed", ui::ToastTone::Alert, 1800);
    }
  }

  void scanAndRenderList() {
    ensureNotesDir();
    noteCount_ = 0;

    auto readNotes = [&](fs::FS& fsRef) {
      File dir = fsRef.open("/notes");
      if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        return;
      }
      File f = dir.openNextFile();
      while (f && noteCount_ < kMaxNotes) {
        const char* base = baseNameOf(f.name());
        if (!f.isDirectory() && base[0] != '\0' && base[0] != '.' &&
            core::conn::isTextViewableExt(base)) {
          auto& n = notes_[noteCount_++];
          snprintf(n.filename, sizeof(n.filename), "%s", base);
          n.size = static_cast<uint32_t>(f.size());
        }
        f.close();
        f = dir.openNextFile();
      }
      dir.close();
    };

    if (useSd_) {
      bsp::SpiGuard guard(mgr_->bsp().spi(), 300);
      if (guard.acquired()) readNotes(SD);
    } else {
      readNotes(LittleFS);
    }

    std::sort(notes_, notes_ + noteCount_, [](const NoteEntry& a, const NoteEntry& b) {
      return strcasecmp(a.filename, b.filename) < 0;
    });

    char lbuf[44];
    snprintf(lbuf, sizeof(lbuf), "%s:/notes · %u note%s", useSd_ ? "SD" : "Flash",
             static_cast<unsigned>(noteCount_), noteCount_ == 1 ? "" : "s");
    lv_label_set_text(locLbl_, lbuf);

    lv_obj_clean(notesCard_);
    if (noteCount_ == 0) {
      lv_obj_t* row = lv_obj_create(notesCard_);
      clearChrome(row);
      lv_obj_set_size(row, LV_PCT(100), 46);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_t* lbl = lv_label_create(row);
      lv_label_set_text(lbl, "No notes yet · Tap New [N] to write one");
      lv_obj_set_style_text_font(lbl, ui::Theme::fontSecondary11(), 0);
      lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kTextSecondary), 0);
      return;
    }

    for (size_t i = 0; i < noteCount_; ++i) {
      char szBuf[20]{};
      core::conn::formatByteSize(notes_[i].size, szBuf, sizeof(szBuf));
      ui::ListRowSpec spec{};
      spec.title = notes_[i].filename;
      spec.value = szBuf;
      spec.monoValue = true;
      spec.icon = &lily_icon_note;
      spec.hue = ui::colors::kHueMessages;
      spec.rightKind = ui::RowRightKind::ValueChevron;
      spec.showTopDivider = (i > 0);
      const auto parts = ui::addListRow(notesCard_, spec, group_);
      lv_obj_set_user_data(parts.row, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
      lv_obj_add_event_cb(
          parts.row,
          [](lv_event_t* e) {
            auto* self = static_cast<NotesScreen*>(lv_event_get_user_data(e));
            lv_obj_t* r = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
            const size_t idx =
                static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(r)));
            if (self != nullptr && idx < self->noteCount_) {
              self->openExistingNote(self->notes_[idx].filename);
            }
          },
          LV_EVENT_CLICKED, this);
    }
  }

  ui::ScreenManager* mgr_ = nullptr;
  lv_group_t* group_ = nullptr;
  lv_obj_t* newBtn_ = nullptr;
  lv_obj_t* secNewBtn_ = nullptr;
  lv_obj_t* sendLocalBtn_ = nullptr;
  lv_obj_t* saveBtn_ = nullptr;
  lv_obj_t* secSendBtn_ = nullptr;
  lv_obj_t* listBackBtn_ = nullptr;
  lv_obj_t* tabBar_ = nullptr;
  lv_obj_t* tabLocalBtn_ = nullptr;
  lv_obj_t* tabSecureBtn_ = nullptr;

  lv_obj_t* listBody_ = nullptr;
  lv_obj_t* locLbl_ = nullptr;
  lv_obj_t* notesCard_ = nullptr;
  lv_obj_t* editBody_ = nullptr;
  lv_obj_t* titleTa_ = nullptr;
  lv_obj_t* contentTa_ = nullptr;
  lv_obj_t* delNoteBtn_ = nullptr;

  lv_obj_t* secListBody_ = nullptr;
  lv_obj_t* secStatusLbl_ = nullptr;
  lv_obj_t* secVaultCard_ = nullptr;

  lv_obj_t* secComposeBody_ = nullptr;
  lv_obj_t* secRecipBtn_ = nullptr;
  lv_obj_t* secBurnBtn_ = nullptr;
  lv_obj_t* secTtlBtn_ = nullptr;
  lv_obj_t* secTitleTa_ = nullptr;
  lv_obj_t* secPassTa_ = nullptr;
  lv_obj_t* secBodyTa_ = nullptr;

  lv_obj_t* secReadBody_ = nullptr;
  lv_obj_t* secReadBanner_ = nullptr;
  lv_obj_t* secReadBannerLbl_ = nullptr;
  lv_obj_t* secUnlockBox_ = nullptr;
  lv_obj_t* secUnlockHintLbl_ = nullptr;
  lv_obj_t* secUnlockTa_ = nullptr;
  lv_obj_t* secPlainBox_ = nullptr;
  lv_obj_t* secPlainTitleLbl_ = nullptr;
  lv_obj_t* secPlainMetaLbl_ = nullptr;
  lv_obj_t* secPlainTextLbl_ = nullptr;
  lv_obj_t* secReadCloseBtn_ = nullptr;
  lv_obj_t* secReadDelBtn_ = nullptr;

  NoteEntry notes_[kMaxNotes]{};
  size_t noteCount_ = 0;
  RecipOption recips_[kMaxRecipients]{};
  size_t recipCount_ = 0;
  size_t recipIdx_ = 0;
  bool composeBurn_ = true;
  uint8_t composeTtlIdx_ = 1U;
  uint32_t readerNoteId_ = 0;
  bool readerUnlocked_ = false;
  bool readerBurnOnClose_ = false;
  uint32_t lastSecRev_ = 0;

  char* textBuf_ = nullptr;
  char activeFilename_[36]{};
  bool useSd_ = true;
  ViewMode mode_ = ViewMode::LocalList;
  bool delConfirm_ = false;
};

}  // namespace

void registerFilesAndNotesScreens(ui::ScreenManager& mgr,
                                  audio::AudioService& audio,
                                  mesh::MeshService* mesh,
                                  mesh::SecureNoteService* secNotes) {
  gFilesAudio = &audio;
  gNotesMesh = mesh;
  gNotesSec = secNotes;
  mgr.registerScreen(core::ScreenId::FilesApp,
                     []() -> ui::IScreen* { return new FilesScreen(); });
  mgr.registerScreen(core::ScreenId::NotesApp,
                     []() -> ui::IScreen* { return new NotesScreen(); });
}

}  // namespace lily::conn
#endif
