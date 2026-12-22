#include "lily/mesh/mesh_service.hpp"

#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <cstdio>
#include <cstring>
#include <esp_random.h>
#include "lily/core/crypto_primitives.hpp"
#include "lily/core/curve25519.hpp"
#include "lily/core/link_budget.hpp"
#include "lily/core/radio_regions.hpp"

namespace lily::mesh {

namespace {

constexpr const char* kNvsNs = "lilyos";
constexpr const char* kNvsIdKey = "mesh_id_v1";
constexpr const char* kMeshDir = "/mesh";
constexpr const char* kChannelsFile = "/mesh/channels.bin";
constexpr const char* kPeersFile = "/mesh/peers.bin";
constexpr const char* kMessagesFile = "/mesh/messages.bin";
constexpr uint32_t kStoreMagic = 0x4C4D5348U;  // "LMSH"
constexpr uint16_t kStoreVersion = 1;
constexpr uint16_t kPeersStoreVersion = 2;

void formatShortFromName(const char* name, uint32_t fallbackId, char out[8]) {
  size_t pos = 0;
  if (name != nullptr) {
    for (size_t i = 0; name[i] != '\0' && pos < 4; ++i) {
      const char c = name[i];
      if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
        out[pos++] = (c >= 'a' && c <= 'z') ? static_cast<char>(c - ('a' - 'A')) : c;
      }
    }
  }
  if (pos == 0) {
    snprintf(out, 8, "%04X", static_cast<unsigned>(fallbackId & 0xFFFFU));
    return;
  }
  out[pos] = '\0';
}

uint32_t fnv1a32(const char* s) {
  uint32_t h = 2166136261U;
  if (s != nullptr) {
    while (*s != '\0') {
      h ^= static_cast<uint8_t>(*s++);
      h *= 16777619U;
    }
  }
  return h;
}

struct FileHeader {
  uint32_t magic = kStoreMagic;
  uint16_t version = kStoreVersion;
  uint16_t count = 0;
};

char toLowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

template <size_t N>
void copyStr(char (&dst)[N], const char* src) {
  if (src == nullptr) {
    dst[0] = '\0';
    return;
  }
  size_t i = 0;
  for (; i + 1 < N && src[i] != '\0'; ++i) {
    dst[i] = src[i];
  }
  dst[i] = '\0';
}

template <size_t N>
void formatPreview(char (&dst)[N], const char* prefix, const char* body) {
  size_t pos = 0;
  if (prefix != nullptr) {
    for (size_t i = 0; prefix[i] != '\0' && pos + 1 < N; ++i) {
      dst[pos++] = prefix[i];
    }
  }
  if (body != nullptr) {
    for (size_t i = 0; body[i] != '\0' && pos + 1 < N; ++i) {
      dst[pos++] = body[i];
    }
  }
  dst[pos] = '\0';
}

bool parseFlexiblePsk(const char* keyStr, uint8_t outRaw[32], size_t& outRawLen) {
  outRawLen = 0;
  if (keyStr == nullptr || keyStr[0] == '\0') {
    outRaw[0] = 0x01;  // Default AQ== shorthand
    outRawLen = 1;
    return true;
  }

  // Trim spaces
  while (*keyStr == ' ' || *keyStr == '\t') ++keyStr;
  const size_t slen = std::strlen(keyStr);
  if (slen == 0) {
    outRaw[0] = 0x01;
    outRawLen = 1;
    return true;
  }

  // Try hex if 32 or 64 hex chars (with optional separators)
  uint8_t hexBuf[32]{};
  const size_t hexLen = core::crypto::hexDecode(keyStr, hexBuf, sizeof(hexBuf));
  if (hexLen == 16 || hexLen == 32) {
    std::memcpy(outRaw, hexBuf, hexLen);
    outRawLen = hexLen;
    return true;
  }

  // Try Base64
  uint8_t b64Buf[32]{};
  size_t b64Len = 0;
  if (core::crypto::base64Decode(keyStr, b64Buf, sizeof(b64Buf), b64Len) &&
      (b64Len == 1 || b64Len == 16 || b64Len == 32)) {
    std::memcpy(outRaw, b64Buf, b64Len);
    outRawLen = b64Len;
    return true;
  }

  return false;
}

}  // namespace

core::Error MeshService::init(bsp::Bsp& bsp, radio::RadioService& radio) {
  if (initialized_) {
    return core::Error::Ok;
  }
  bsp_ = &bsp;
  radio_ = &radio;

  loadOrCreateIdentity();
  packetIdCounter_ = esp_random();
  if (packetIdCounter_ == 0) {
    packetIdCounter_ = 0x1001U;
  }

  loadChannelsFromFs();
  ensureDefaultChannels();
  syncDefaultMeshtasticChannel();
  loadPeersFromFs();
  loadMessagesFromFs();

  selectedThread_ = core::ThreadKey{activeProtocol(), true,
                                    (activeProtocol() == core::MeshProtocol::MeshCore) ? uint8_t{1}
                                                                                       : uint8_t{0},
                                    0};
  initialized_ = true;
  ++revision_;
  return core::Error::Ok;
}

void MeshService::loadOrCreateIdentity() {
  Preferences prefs;
  bool loaded = false;
  if (prefs.begin(kNvsNs, false)) {
    if (prefs.isKey(kNvsIdKey)) {
      MeshIdentity tmp{};
      if (prefs.getBytes(kNvsIdKey, &tmp, sizeof(tmp)) == sizeof(tmp) &&
          tmp.version == MeshIdentity::kVersion && tmp.meshtasticNodeId != 0 &&
          tmp.meshtasticNodeId != core::meshtastic::kBroadcastAddr) {
        id_ = tmp;
        loaded = true;
      }
    }
    if (!loaded) {
      id_ = MeshIdentity{};
      id_.version = MeshIdentity::kVersion;
      const uint64_t mac = ESP.getEfuseMac();
      uint32_t nodeId = static_cast<uint32_t>((mac >> 16) & 0xFFFFFFFFULL);
      if (nodeId == 0 || nodeId == core::meshtastic::kBroadcastAddr) {
        nodeId = esp_random();
      }
      id_.meshtasticNodeId = nodeId;
      esp_fill_random(id_.x25519Priv, 32);
      core::crypto::x25519Clamp(id_.x25519Priv);
      core::crypto::x25519PublicFromPrivate(id_.x25519Pub, id_.x25519Priv);

      esp_fill_random(id_.ed25519Seed, 32);
      core::crypto::ed25519KeypairFromSeed(id_.ed25519Seed, id_.ed25519Pub, id_.ed25519Scalar);

      prefs.putBytes(kNvsIdKey, &id_, sizeof(id_));
    }
    prefs.end();
  }
}

void MeshService::ensureDefaultChannels() {
  bool hasMeshDefault = false;
  bool hasMcPublic = false;
  for (size_t i = 0; i < channelCount_; ++i) {
    if (channels_[i].protocol == core::MeshProtocol::Meshtastic && channels_[i].isDefault) {
      hasMeshDefault = true;
    }
    if (channels_[i].protocol == core::MeshProtocol::MeshCore && channels_[i].isDefault) {
      hasMcPublic = true;
    }
  }

  if (!hasMeshDefault && channelCount_ < kMaxChannels) {
    core::MeshChannel ch{};
    ch.id = 0;
    ch.protocol = core::MeshProtocol::Meshtastic;
    std::strcpy(ch.name, "LongFast");
    const uint8_t aq = 0x01;
    core::meshtastic::expandPsk(&aq, 1, ch.psk, ch.pskLen);
    ch.hashByte = core::meshtastic::computeChannelHash(ch.name, ch.psk, ch.pskLen);
    ch.isDefault = true;
    channels_[channelCount_++] = ch;
  }

  if (!hasMcPublic && channelCount_ < kMaxChannels) {
    core::MeshChannel ch{};
    ch.id = 1;
    ch.protocol = core::MeshProtocol::MeshCore;
    std::strcpy(ch.name, "#public");
    std::memcpy(ch.psk, core::meshcore::kPublicKey, 16);
    ch.pskLen = 16;
    ch.hashByte = core::meshcore::computeChannelHash(ch.psk);
    ch.isDefault = true;
    channels_[channelCount_++] = ch;
  }
}

namespace {
bool isBuiltInMeshtasticPresetName(const char* name) {
  if (name == nullptr || name[0] == '\0') return true;
  for (size_t i = 0; i < core::presetCount(); ++i) {
    const auto& p = core::presetInfo(static_cast<core::ModemPresetId>(i));
    if (p.profile == core::RadioProfile::Meshtastic && p.presetChannelName != nullptr &&
        std::strcmp(name, p.presetChannelName) == 0) {
      return true;
    }
  }
  return false;
}
}  // namespace

void MeshService::syncDefaultMeshtasticChannel() {
  if (radio_ == nullptr) return;
  const auto& rc = (radio_->config().profile == core::RadioProfile::Meshtastic)
                       ? radio_->config()
                       : radio_->savedProfileConfig(core::RadioProfile::Meshtastic);
  const auto& pInfo = core::presetInfo(rc.preset);
  const char* targetName = nullptr;
  if (pInfo.profile == core::RadioProfile::Meshtastic) {
    targetName = pInfo.presetChannelName;
  } else {
    if (rc.sf == 11 && rc.bwHz == 500000U) {
      targetName = "LongTurbo";
    } else if (rc.sf == 11 && rc.bwHz == 250000U) {
      targetName = "LongFast";
    } else if (rc.sf == 9 && rc.bwHz == 250000U) {
      targetName = "MediumFast";
    } else if (rc.sf == 7 && rc.bwHz == 250000U) {
      targetName = "ShortFast";
    }
  }
  if (targetName == nullptr) return;
  for (size_t i = 0; i < channelCount_; ++i) {
    if (channels_[i].protocol == core::MeshProtocol::Meshtastic && channels_[i].isDefault) {
      // Never overwrite a user's custom Primary channel name (e.g. set via QR Replace)
      if (!isBuiltInMeshtasticPresetName(channels_[i].name)) {
        return;
      }
      if (std::strcmp(channels_[i].name, targetName) != 0) {
        snprintf(channels_[i].name, sizeof(channels_[i].name), "%s", targetName);
        channels_[i].hashByte = core::meshtastic::computeChannelHash(
            channels_[i].name, channels_[i].psk, channels_[i].pskLen);
        ++revision_;
      }
      return;
    }
  }
}

core::MeshProtocol MeshService::activeProtocol() const {
  if (radio_ != nullptr && radio_->config().profile == core::RadioProfile::MeshCore) {
    return core::MeshProtocol::MeshCore;
  }
  return core::MeshProtocol::Meshtastic;
}

void MeshService::formatShortName(char out[5]) const {
  const char* nm = (bsp_ != nullptr) ? bsp_->settings().nodeName : "LILY";
  size_t pos = 0;
  for (size_t i = 0; nm[i] != '\0' && pos < 4; ++i) {
    const char c = nm[i];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      out[pos++] = (c >= 'a' && c <= 'z') ? static_cast<char>(c - ('a' - 'A')) : c;
    }
  }
  if (pos == 0) {
    std::strcpy(out, "LILY");
    return;
  }
  out[pos] = '\0';
}

uint32_t MeshService::nextPacketId() {
  ++packetIdCounter_;
  if (packetIdCounter_ == 0) ++packetIdCounter_;
  return packetIdCounter_;
}

uint32_t MeshService::currentEpochSec() const {
  if (posProvider_ != nullptr) {
    core::PositionSample ps{};
    if (posProvider_(ps, posCtx_) && ps.epochSec > 1700000000U) {
      return ps.epochSec;
    }
  }
  return millis() / 1000U;
}

uint8_t MeshService::allocateChannelId() const {
  for (uint8_t cand = 2; cand < 250; ++cand) {
    if (findChannelById(cand) == nullptr) {
      return cand;
    }
  }
  return 250;
}

const core::MeshChannel* MeshService::findChannelById(uint8_t id) const {
  for (size_t i = 0; i < channelCount_; ++i) {
    if (channels_[i].id == id) return &channels_[i];
  }
  return nullptr;
}

core::MeshChannel* MeshService::findChannelMut(uint8_t id) {
  for (size_t i = 0; i < channelCount_; ++i) {
    if (channels_[i].id == id) return &channels_[i];
  }
  return nullptr;
}

const core::MeshPeer* MeshService::findPeer(core::MeshProtocol proto, uint32_t nodeId) const {
  for (size_t i = 0; i < peerCount_; ++i) {
    if (peers_[i].protocol == proto && peers_[i].nodeId == nodeId) {
      return &peers_[i];
    }
  }
  return nullptr;
}

core::MeshPeer* MeshService::upsertPeer(core::MeshProtocol proto, uint32_t nodeId) {
  for (size_t i = 0; i < peerCount_; ++i) {
    if (peers_[i].protocol == proto && peers_[i].nodeId == nodeId) {
      return &peers_[i];
    }
  }
  size_t slot = peerCount_;
  if (peerCount_ < kMaxPeers) {
    ++peerCount_;
  } else {
    // Prefer evicting oldest Repeater/Sensor with no unread messages before evicting Chat/Room peers
    auto isInfra = [](const core::MeshPeer& p) {
      return p.protocol == core::MeshProtocol::MeshCore && (p.nodeRole == 2U || p.nodeRole == 4U);
    };
    slot = 0;
    bool foundInfra = false;
    uint32_t oldest = 0xFFFFFFFFU;
    for (size_t i = 0; i < kMaxPeers; ++i) {
      if (peers_[i].unread > 0) continue;
      const bool inf = isInfra(peers_[i]);
      if (inf && (!foundInfra || peers_[i].lastHeardSec < oldest)) {
        foundInfra = true;
        oldest = peers_[i].lastHeardSec;
        slot = i;
      } else if (!foundInfra && peers_[i].lastHeardSec < oldest) {
        oldest = peers_[i].lastHeardSec;
        slot = i;
      }
    }
  }
  peers_[slot] = core::MeshPeer{};
  peers_[slot].protocol = proto;
  peers_[slot].nodeId = nodeId;
  snprintf(peers_[slot].shortName, sizeof(peers_[slot].shortName), "%04X",
           static_cast<unsigned>(nodeId & 0xFFFFU));
  snprintf(peers_[slot].longName, sizeof(peers_[slot].longName), "Node %04X",
           static_cast<unsigned>(nodeId & 0xFFFFU));
  dirtyPeers_ = true;
  return &peers_[slot];
}

core::Error MeshService::addMeshtasticChannel(const char* name,
                                              const char* keyStr,
                                              uint8_t* outId) {
  if (name == nullptr || name[0] == '\0') return core::Error::InvalidArg;
  if (channelCount_ >= kMaxChannels) return core::Error::OutOfMemory;

  uint8_t rawPsk[32]{};
  size_t rawLen = 0;
  if (!parseFlexiblePsk(keyStr, rawPsk, rawLen)) return core::Error::InvalidArg;

  core::MeshChannel ch{};
  ch.id = allocateChannelId();
  ch.protocol = core::MeshProtocol::Meshtastic;
  snprintf(ch.name, sizeof(ch.name), "%s", name);
  core::meshtastic::expandPsk(rawPsk, rawLen, ch.psk, ch.pskLen);
  ch.hashByte = core::meshtastic::computeChannelHash(ch.name, ch.psk, ch.pskLen);
  ch.isDefault = false;

  // Deduplicate by protocol + name + hashByte
  for (size_t i = 0; i < channelCount_; ++i) {
    if (channels_[i].protocol == ch.protocol && std::strcmp(channels_[i].name, ch.name) == 0 &&
        channels_[i].hashByte == ch.hashByte) {
      if (outId != nullptr) *outId = channels_[i].id;
      return core::Error::Ok;
    }
  }

  channels_[channelCount_++] = ch;
  removeHeardHint(core::MeshProtocol::Meshtastic, ch.hashByte);
  if (outId != nullptr) *outId = ch.id;
  saveChannelsToFs();
  ++revision_;
  return core::Error::Ok;
}

core::Error MeshService::applyMeshtasticChannelTable(const MeshtasticSlotSpec slots[8]) {
  if (slots == nullptr) return core::Error::InvalidArg;

  // Determine default primary channel name from saved/active Meshtastic radio preset
  const char* presetDefaultName = "LongFast";
  if (radio_ != nullptr) {
    const auto& mtRc = (radio_->config().profile == core::RadioProfile::Meshtastic)
                           ? radio_->config()
                           : radio_->savedProfileConfig(core::RadioProfile::Meshtastic);
    const auto& pi = core::presetInfo(mtRc.preset);
    if (pi.profile == core::RadioProfile::Meshtastic && pi.presetChannelName != nullptr &&
        pi.presetChannelName[0] != '\0') {
      presetDefaultName = pi.presetChannelName;
    }
  }

  // Snapshot old channels into PSRAM scratch (zero loopTask stack pressure)
  core::MeshChannel* oldCh = oldChScratch_;
  const size_t oldCount = channelCount_;
  for (size_t i = 0; i < oldCount; ++i) oldCh[i] = channels_[i];

  core::MeshChannel* nextCh = nextChScratch_;
  size_t nextCount = 0;
  bool usedOld[kMaxChannels]{};

  // First, rebuild Meshtastic channels in exact slot order (0..7)
  bool wrotePrimary = false;
  for (size_t s = 0; s < 8U && nextCount < kMaxChannels; ++s) {
    const auto& spec = slots[s];
    if (spec.role == 0U && s > 0U) continue;

    core::MeshChannel ch{};
    ch.protocol = core::MeshProtocol::Meshtastic;
    const bool isPrim = (s == 0U || spec.role == 1U) && !wrotePrimary;
    ch.isDefault = isPrim;
    if (isPrim) wrotePrimary = true;

    if (spec.name[0] != '\0') {
      snprintf(ch.name, sizeof(ch.name), "%s", spec.name);
    } else if (isPrim) {
      snprintf(ch.name, sizeof(ch.name), "%s", presetDefaultName);
    } else {
      snprintf(ch.name, sizeof(ch.name), "Channel %u", static_cast<unsigned>(s));
    }

    if (spec.role == 0U && s == 0U) {
      // Never allow Primary slot 0 to vanish completely; keep default AQ==
      const uint8_t aq = 0x01U;
      core::meshtastic::expandPsk(&aq, 1U, ch.psk, ch.pskLen);
    } else {
      core::meshtastic::expandPsk(spec.psk, spec.pskLen, ch.psk, ch.pskLen);
    }
    ch.hashByte = core::meshtastic::computeChannelHash(ch.name, ch.psk, ch.pskLen);

    // Match existing channel metadata/ID if unchanged
    bool matched = false;
    if (isPrim) {
      ch.id = 0U;
      for (size_t i = 0; i < oldCount; ++i) {
        if (!usedOld[i] && oldCh[i].protocol == core::MeshProtocol::Meshtastic &&
            oldCh[i].isDefault) {
          ch.unread = oldCh[i].unread;
          ch.lastActivitySec = oldCh[i].lastActivitySec;
          std::memcpy(ch.lastPreview, oldCh[i].lastPreview, sizeof(ch.lastPreview));
          usedOld[i] = true;
          matched = true;
          break;
        }
      }
    } else {
      for (size_t i = 0; i < oldCount; ++i) {
        if (!usedOld[i] && oldCh[i].protocol == core::MeshProtocol::Meshtastic &&
            !oldCh[i].isDefault && std::strcmp(oldCh[i].name, ch.name) == 0 &&
            oldCh[i].hashByte == ch.hashByte) {
          ch.id = oldCh[i].id;
          ch.unread = oldCh[i].unread;
          ch.lastActivitySec = oldCh[i].lastActivitySec;
          std::memcpy(ch.lastPreview, oldCh[i].lastPreview, sizeof(ch.lastPreview));
          usedOld[i] = true;
          matched = true;
          break;
        }
      }
    }
    if (!matched && !isPrim) {
      // Allocate an unused channel ID not colliding with any old or already-assigned channel
      uint8_t cand = 2U;
      while (cand < 250U) {
        bool clash = false;
        for (size_t i = 0; i < oldCount; ++i) {
          if (oldCh[i].id == cand) {
            clash = true;
            break;
          }
        }
        for (size_t i = 0; !clash && i < nextCount; ++i) {
          if (nextCh[i].id == cand) {
            clash = true;
            break;
          }
        }
        if (!clash) break;
        ++cand;
      }
      ch.id = cand;
    }

    nextCh[nextCount++] = ch;
    removeHeardHint(core::MeshProtocol::Meshtastic, ch.hashByte);
  }

  // Append ALL existing MeshCore channels untouched
  for (size_t i = 0; i < oldCount && nextCount < kMaxChannels; ++i) {
    if (oldCh[i].protocol == core::MeshProtocol::MeshCore) {
      nextCh[nextCount++] = oldCh[i];
    }
  }

  channelCount_ = nextCount;
  for (size_t i = 0; i < nextCount; ++i) channels_[i] = nextCh[i];
  ensureDefaultChannels();
  saveChannelsToFs();
  ++revision_;
  return core::Error::Ok;
}

core::Error MeshService::addMeshCoreHashtagChannel(const char* name, uint8_t* outId) {
  if (name == nullptr || name[0] == '\0') return core::Error::InvalidArg;
  if (channelCount_ >= kMaxChannels) return core::Error::OutOfMemory;

  char norm[24]{};
  size_t pos = 0;
  norm[pos++] = '#';
  const char* p = (*name == '#') ? (name + 1) : name;
  while (*p != '\0' && pos + 1 < sizeof(norm)) {
    if (*p != ' ' && *p != '\t') {
      norm[pos++] = toLowerAscii(*p);
    }
    ++p;
  }
  norm[pos] = '\0';
  if (pos <= 1) return core::Error::InvalidArg;

  if (std::strcmp(norm, "#public") == 0) {
    if (outId != nullptr) *outId = 1;
    return core::Error::Ok;
  }

  for (size_t i = 0; i < channelCount_; ++i) {
    if (channels_[i].protocol == core::MeshProtocol::MeshCore &&
        std::strcmp(channels_[i].name, norm) == 0) {
      if (outId != nullptr) *outId = channels_[i].id;
      return core::Error::Ok;
    }
  }

  core::MeshChannel ch{};
  ch.id = allocateChannelId();
  ch.protocol = core::MeshProtocol::MeshCore;
  std::strcpy(ch.name, norm);
  uint8_t kdf[32]{};
  core::crypto::sha256(reinterpret_cast<const uint8_t*>(norm), std::strlen(norm), kdf);
  std::memcpy(ch.psk, kdf, 16);
  ch.pskLen = 16;
  uint8_t hdig[32]{};
  core::crypto::sha256(ch.psk, 16, hdig);
  ch.hashByte = hdig[0];
  ch.isHashtag = true;

  channels_[channelCount_++] = ch;
  removeHeardHint(core::MeshProtocol::MeshCore, ch.hashByte);
  if (outId != nullptr) *outId = ch.id;
  saveChannelsToFs();
  ++revision_;
  return core::Error::Ok;
}

core::Error MeshService::addMeshCorePskChannel(const char* name,
                                               const char* keyStr,
                                               uint8_t* outId) {
  if (name == nullptr || name[0] == '\0') return core::Error::InvalidArg;
  if (channelCount_ >= kMaxChannels) return core::Error::OutOfMemory;

  uint8_t rawPsk[32]{};
  size_t rawLen = 0;
  if (!parseFlexiblePsk(keyStr, rawPsk, rawLen) || rawLen < 16) return core::Error::InvalidArg;

  core::MeshChannel ch{};
  ch.id = allocateChannelId();
  ch.protocol = core::MeshProtocol::MeshCore;
  snprintf(ch.name, sizeof(ch.name), "%s", name);
  std::memcpy(ch.psk, rawPsk, 16);
  ch.pskLen = 16;
  uint8_t hdig[32]{};
  core::crypto::sha256(ch.psk, 16, hdig);
  ch.hashByte = hdig[0];

  channels_[channelCount_++] = ch;
  removeHeardHint(core::MeshProtocol::MeshCore, ch.hashByte);
  if (outId != nullptr) *outId = ch.id;
  saveChannelsToFs();
  ++revision_;
  return core::Error::Ok;
}

core::Error MeshService::removeChannel(uint8_t channelId) {
  for (size_t i = 0; i < channelCount_; ++i) {
    if (channels_[i].id == channelId) {
      if (channels_[i].isDefault) return core::Error::Blocked;
      for (size_t j = i + 1; j < channelCount_; ++j) {
        channels_[j - 1] = channels_[j];
      }
      --channelCount_;
      saveChannelsToFs();
      ++revision_;
      return core::Error::Ok;
    }
  }
  return core::Error::NotFound;
}

void MeshService::appendMessage(const core::MeshMessage& msg) {
  core::MeshMessage stored = msg;
  stored.seqId = nextSeqId_++;
  messages_[msgHead_] = stored;
  msgHead_ = (msgHead_ + 1U) % kMaxMessages;
  if (msgCount_ < kMaxMessages) ++msgCount_;
  dirtyMessages_ = true;
  ++revision_;
}

const core::MeshMessage* MeshService::messageAt(size_t chronoIdx) const {
  if (chronoIdx >= msgCount_) return nullptr;
  const size_t start = (msgHead_ + kMaxMessages - msgCount_) % kMaxMessages;
  return &messages_[(start + chronoIdx) % kMaxMessages];
}

uint16_t MeshService::totalUnreadCount() const {
  uint16_t sum = 0;
  for (size_t i = 0; i < channelCount_; ++i) sum += channels_[i].unread;
  for (size_t i = 0; i < peerCount_; ++i) sum += peers_[i].unread;
  return sum;
}

void MeshService::markThreadRead(const core::ThreadKey& key) {
  bool changed = false;
  if (key.isChannel) {
    core::MeshChannel* ch = findChannelMut(key.channelId);
    if (ch != nullptr && ch->unread > 0) {
      ch->unread = 0;
      changed = true;
    }
  } else {
    for (size_t i = 0; i < peerCount_; ++i) {
      if (peers_[i].protocol == key.protocol && peers_[i].nodeId == key.peerNodeId &&
          peers_[i].unread > 0) {
        peers_[i].unread = 0;
        changed = true;
      }
    }
  }
  if (changed) ++revision_;
}

bool MeshService::isDuplicate(uint32_t from, uint32_t id) {
  for (size_t i = 0; i < kDedupCap; ++i) {
    if (dedup_[i].from == from && dedup_[i].id == id && id != 0) {
      return true;
    }
  }
  dedup_[dedupHead_] = DedupEntry{from, id};
  dedupHead_ = (dedupHead_ + 1U) % kDedupCap;
  return false;
}

void MeshService::suggestNameForHash(core::MeshProtocol proto,
                                     uint8_t hashByte,
                                     char out[24]) const {
  out[0] = '\0';
  if (proto == core::MeshProtocol::Meshtastic) {
    static constexpr const char* kMeshPresets[] = {
        "LongTurbo", "LongFast",  "MediumFast", "MediumSlow", "ShortFast",
        "ShortSlow", "ShortTurbo", "LongMod",   "LongSlow",   "VLongSlow",
    };
    for (const char* nm : kMeshPresets) {
      if (core::meshtastic::computeChannelHash(nm, core::meshtastic::kDefaultPsk, 16) == hashByte) {
        snprintf(out, 24, "%s", nm);
        return;
      }
    }
  } else {
    core::meshcore::matchKnownHashtagHash(hashByte, out, 24);
  }
}

void MeshService::recordHeardHash(core::MeshProtocol proto,
                                  uint8_t hashByte,
                                  float rssiDbm,
                                  const char* verifiedName) {
  for (size_t i = 0; i < hintCount_; ++i) {
    if (hints_[i].protocol == proto && hints_[i].hashByte == hashByte) {
      ++hints_[i].packetCount;
      hints_[i].lastRssiDbm = rssiDbm;
      hints_[i].lastSeenSec = currentEpochSec();
      if (verifiedName != nullptr && verifiedName[0] != '\0') {
        copyStr(hints_[i].suggestedName, verifiedName);
      }
      ++revision_;
      return;
    }
  }
  size_t slot = hintCount_;
  if (hintCount_ < kMaxHeardHints) {
    ++hintCount_;
  } else {
    // Prefer replacing an unnamed private hash before evicting a verified public channel
    slot = kMaxHeardHints - 1;
    for (size_t i = 0; i < kMaxHeardHints; ++i) {
      if (hints_[i].suggestedName[0] == '\0') {
        slot = i;
        break;
      }
    }
  }
  hints_[slot] = core::HeardChannelHint{};
  hints_[slot].protocol = proto;
  hints_[slot].hashByte = hashByte;
  hints_[slot].packetCount = 1;
  hints_[slot].lastRssiDbm = rssiDbm;
  hints_[slot].lastSeenSec = currentEpochSec();
  if (verifiedName != nullptr && verifiedName[0] != '\0') {
    copyStr(hints_[slot].suggestedName, verifiedName);
  } else if (proto == core::MeshProtocol::Meshtastic) {
    suggestNameForHash(proto, hashByte, hints_[slot].suggestedName);
  }
  ++revision_;
}

void MeshService::removeHeardHint(core::MeshProtocol proto, uint8_t hashByte) {
  for (size_t i = 0; i < hintCount_; ++i) {
    if (hints_[i].protocol == proto && hints_[i].hashByte == hashByte) {
      for (size_t j = i + 1; j < hintCount_; ++j) {
        hints_[j - 1] = hints_[j];
      }
      --hintCount_;
      return;
    }
  }
}

void MeshService::clearHeardHints() {
  hintCount_ = 0;
  ++revision_;
}

void MeshService::handleRxPacket(const radio::RadioPacket& pkt) {
  if (!initialized_ || pkt.crcError || pkt.len == 0) return;
  syncDefaultMeshtasticChannel();
  if (activeProtocol() == core::MeshProtocol::Meshtastic) {
    handleMeshtasticRx(pkt);
  } else {
    handleMeshCoreRx(pkt);
  }
}

void MeshService::scanTextForHashtagHints(const char* text, float rssiDbm) {
  if (text == nullptr) return;
  const char* p = text;
  while (*p != '\0') {
    if (*p == '#' && (p == text || p[-1] == ' ' || p[-1] == '\n' || p[-1] == '(')) {
      char tag[24]{};
      size_t len = 0;
      tag[len++] = '#';
      ++p;
      while (*p != '\0' && len + 1 < sizeof(tag)) {
        const char c = *p;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_') {
          tag[len++] = toLowerAscii(c);
          ++p;
        } else {
          break;
        }
      }
      tag[len] = '\0';
      if (len >= 3) {
        bool alreadyJoined = false;
        for (size_t i = 0; i < channelCount_; ++i) {
          if (channels_[i].protocol == core::MeshProtocol::MeshCore &&
              std::strcmp(channels_[i].name, tag) == 0) {
            alreadyJoined = true;
            break;
          }
        }
        if (!alreadyJoined) {
          uint8_t key16[16]{};
          if (core::meshcore::deriveHashtagKey(tag, key16)) {
            const uint8_t h = core::meshcore::computeChannelHash(key16);
            recordHeardHash(core::MeshProtocol::MeshCore, h, rssiDbm, tag);
          }
        }
      }
    } else {
      ++p;
    }
  }
}

void MeshService::handleMeshCoreRx(const radio::RadioPacket& pkt) {
  core::meshcore::FrameView fv{};
  if (!core::meshcore::parseFrame(pkt.data, pkt.len, fv)) {
    return;
  }
  Serial.printf("[MC RAW] route=%u type=%u hops=%u hsz=%u plen=%u rssi=%.0f snr=%.1f\n",
                static_cast<unsigned>(fv.routeType), static_cast<unsigned>(fv.payloadType),
                static_cast<unsigned>(fv.hopCount), static_cast<unsigned>(fv.pathHashSize),
                static_cast<unsigned>(fv.payloadLen), static_cast<double>(pkt.rssiDbm),
                static_cast<double>(pkt.snrDb));

  if ((fv.payloadType == core::meshcore::PayloadType::GrpData ||
       fv.payloadType == core::meshcore::PayloadType::RawCustom) &&
      fv.payload != nullptr && fv.payloadLen > 0) {
    if (rawDataCb_ != nullptr) {
      rawDataCb_(core::MeshProtocol::MeshCore, 0U, fv.payload, fv.payloadLen, pkt.rssiDbm,
                 pkt.snrDb, fv.hopCount, rawDataCtx_);
    }
    return;
  }

  const bool ok = core::meshcore::decodePacket(pkt.data, pkt.len, id_.ed25519Scalar, id_.ed25519Pub,
                                               peers_, peerCount_, channels_, channelCount_,
                                               mcDecScratch_);
  if (!ok) {
    if (mcDecScratch_.hasUnmatchedChannelHash) {
      char verifiedTag[24]{};
      const bool verified = core::meshcore::matchKnownHashtagPacket(
          fv.payload, fv.payloadLen, verifiedTag, sizeof(verifiedTag));
      recordHeardHash(core::MeshProtocol::MeshCore, mcDecScratch_.rawChannelHash, pkt.rssiDbm,
                      verified ? verifiedTag : nullptr);
      Serial.printf("[MC HINT] chHash=0x%02X %s rssi=%.0f\n", mcDecScratch_.rawChannelHash,
                    verified ? verifiedTag : "(private/unlisted)",
                    static_cast<double>(pkt.rssiDbm));
    }
    return;
  }

  // --- Signed ADVERT (Discovers Users, Repeaters, Room Servers, Sensors) ---
  if (mcDecScratch_.payloadType == core::meshcore::PayloadType::Advert &&
      mcDecScratch_.signatureValid) {
    if (std::memcmp(mcDecScratch_.advertPubKey, id_.ed25519Pub, 32) == 0) {
      return;  // Ignore our own echo
    }
    if (isDuplicate(mcDecScratch_.senderNodeId, mcDecScratch_.timestampSec ^ 0xAD01U)) {
      return;
    }

    core::MeshPeer* peer = upsertPeer(core::MeshProtocol::MeshCore, mcDecScratch_.senderNodeId);
    std::memcpy(peer->pubKey, mcDecScratch_.advertPubKey, 32);
    peer->hasPubKey = true;
    peer->pubHash = mcDecScratch_.advertPubKey[0];
    peer->nodeRole = static_cast<uint8_t>(mcDecScratch_.advertRole);
    peer->lastRssiDbm = pkt.rssiDbm;
    peer->lastSnrDb = pkt.snrDb;
    peer->lastHops = fv.hopCount;
    peer->lastHeardSec = currentEpochSec();

    if (mcDecScratch_.advertName[0] != '\0') {
      copyStr(peer->longName, mcDecScratch_.advertName);
      formatShortFromName(mcDecScratch_.advertName, peer->nodeId, peer->shortName);
    }
    if (mcDecScratch_.hasPosition) {
      peer->hasPosition = true;
      peer->latE7 = mcDecScratch_.latE7;
      peer->lonE7 = mcDecScratch_.lonE7;
    }
    if (peer->lastPreview[0] == '\0') {
      snprintf(peer->lastPreview, sizeof(peer->lastPreview), "%s · %u hop%s",
               core::meshcore::nodeRoleLabel(peer->nodeRole), static_cast<unsigned>(fv.hopCount),
               fv.hopCount == 1 ? "" : "s");
    }
    dirtyPeers_ = true;
    ++revision_;
    Serial.printf("[MC ADVERT] %s [%s] id=%08lx hops=%u rssi=%.0f\n", peer->longName,
                  core::meshcore::nodeRoleLabel(peer->nodeRole),
                  static_cast<unsigned long>(peer->nodeId), static_cast<unsigned>(fv.hopCount),
                  static_cast<double>(pkt.rssiDbm));
    if (peerUpdatedCb_ != nullptr) {
      peerUpdatedCb_(*peer, peerUpdatedCtx_);
    }
    return;
  }

  // --- GRP_TXT (Channel Broadcast: #public, #hashtag, or PSK) ---
  if (mcDecScratch_.payloadType == core::meshcore::PayloadType::GrpTxt &&
      mcDecScratch_.decrypted && mcDecScratch_.text[0] != '\0') {
    if (isDuplicate(fnv1a32(mcDecScratch_.senderName), mcDecScratch_.timestampSec)) {
      return;
    }
    core::MeshMessage msg{};
    msg.protocol = core::MeshProtocol::MeshCore;
    msg.isChannel = true;
    msg.channelId = mcDecScratch_.matchedChannelId;
    msg.packetId = mcDecScratch_.timestampSec;
    msg.timestampSec = currentEpochSec();
    msg.rssiDbm = pkt.rssiDbm;
    msg.snrDb = pkt.snrDb;
    msg.hops = fv.hopCount;
    msg.outgoing = false;
    copyStr(msg.senderName, mcDecScratch_.senderName);
    copyStr(msg.text, mcDecScratch_.text);
    appendMessage(msg);

    core::MeshChannel* ch = findChannelMut(msg.channelId);
    if (ch != nullptr) {
      ++ch->unread;
      ch->lastActivitySec = msg.timestampSec;
      char prefix[24]{};
      snprintf(prefix, sizeof(prefix), "%.16s: ", msg.senderName);
      formatPreview(ch->lastPreview, prefix, msg.text);
    }
    scanTextForHashtagHints(msg.text, pkt.rssiDbm);

    Serial.printf("[MC GRP] ch=%s from=%s: %s\n", ch ? ch->name : "?", msg.senderName, msg.text);
    if (msgCb_ != nullptr) {
      msgCb_(msg, msgCtx_);
    }
    return;
  }

  // --- TXT_MSG (Direct Encrypted X25519 DM) ---
  if (mcDecScratch_.payloadType == core::meshcore::PayloadType::TxtMsg &&
      mcDecScratch_.decrypted && mcDecScratch_.text[0] != '\0') {
    if (isDuplicate(mcDecScratch_.senderNodeId, mcDecScratch_.timestampSec)) {
      return;
    }
    core::MeshPeer* peer = upsertPeer(core::MeshProtocol::MeshCore, mcDecScratch_.senderNodeId);
    peer->lastRssiDbm = pkt.rssiDbm;
    peer->lastSnrDb = pkt.snrDb;
    peer->lastHops = fv.hopCount;
    peer->lastHeardSec = currentEpochSec();
    ++peer->unread;
    copyStr(peer->lastPreview, mcDecScratch_.text);
    dirtyPeers_ = true;

    core::MeshMessage msg{};
    msg.protocol = core::MeshProtocol::MeshCore;
    msg.isChannel = false;
    msg.peerNodeId = mcDecScratch_.senderNodeId;
    msg.packetId = mcDecScratch_.expectedAckHash;
    msg.timestampSec = currentEpochSec();
    msg.rssiDbm = pkt.rssiDbm;
    msg.snrDb = pkt.snrDb;
    msg.hops = fv.hopCount;
    msg.outgoing = false;
    msg.pkiEncrypted = true;
    copyStr(msg.senderName, peer->longName);
    copyStr(msg.text, mcDecScratch_.text);
    appendMessage(msg);

    if (!radio_->metrics().listenOnly && mcDecScratch_.expectedAckHash != 0) {
      pendingMcAck_.active = true;
      pendingMcAck_.sendAtMs = millis() + 200U;
      pendingMcAck_.ackHash = mcDecScratch_.expectedAckHash;
    }

    Serial.printf("[MC DM] from=%s: %s\n", msg.senderName, msg.text);
    if (msgCb_ != nullptr) {
      msgCb_(msg, msgCtx_);
    }
    return;
  }

  // --- ACK (4-byte delivery confirmation) ---
  if (mcDecScratch_.payloadType == core::meshcore::PayloadType::Ack &&
      mcDecScratch_.ackHash != 0) {
    for (size_t i = 0; i < msgCount_; ++i) {
      const size_t idx = (msgHead_ + kMaxMessages - msgCount_ + i) % kMaxMessages;
      if (messages_[idx].protocol == core::MeshProtocol::MeshCore && messages_[idx].outgoing &&
          messages_[idx].packetId == mcDecScratch_.ackHash) {
        messages_[idx].delivered = true;
        dirtyMessages_ = true;
        ++revision_;
        break;
      }
    }
  }
}

void MeshService::trackMeshtasticTx(uint32_t packetId,
                                    uint32_t msgSeqId,
                                    bool wantAck,
                                    const uint8_t* wire,
                                    size_t wireLen) {
  if (packetId == 0U || wire == nullptr || wireLen == 0U || wireLen > sizeof(PendingMtTx::wire)) {
    return;
  }
  size_t pick = 0;
  bool foundFree = false;
  for (size_t i = 0; i < kPendingMtTxCap; ++i) {
    if (!pendingMtTx_[i].active) {
      pick = i;
      foundFree = true;
      break;
    }
    if (static_cast<int32_t>(pendingMtTx_[i].nextActionMs - pendingMtTx_[pick].nextActionMs) < 0) {
      pick = i;
    }
  }
  (void)foundFree;
  auto& e = pendingMtTx_[pick];
  e = PendingMtTx{};
  e.active = true;
  e.wantAck = wantAck;
  e.txDone = false;
  e.packetId = packetId;
  e.msgSeqId = msgSeqId;
  e.retriesLeft = wantAck ? 2U : 0U;
  e.nextActionMs = millis() + (wantAck ? 6500U : 1500U);
  std::memcpy(e.wire, wire, wireLen);
  e.wireLen = wireLen;
}

void MeshService::resolveMeshtasticTx(uint32_t packetId,
                                      uint32_t errorReason,
                                      uint32_t ackFromNode) {
  if (packetId == 0U) return;
  for (size_t i = 0; i < kPendingMtTxCap; ++i) {
    if (pendingMtTx_[i].active && pendingMtTx_[i].packetId == packetId) {
      pendingMtTx_[i].active = false;
    }
  }
  for (size_t i = 0; i < msgCount_; ++i) {
    const size_t idx = (msgHead_ + kMaxMessages - msgCount_ + i) % kMaxMessages;
    if (messages_[idx].outgoing && messages_[idx].protocol == core::MeshProtocol::Meshtastic &&
        messages_[idx].packetId == packetId) {
      if (errorReason == 0U) {
        messages_[idx].delivered = true;
        messages_[idx].failed = false;
      } else {
        messages_[idx].failed = true;
      }
      dirtyMessages_ = true;
      ++revision_;
      break;
    }
  }
  if (routingAckCb_ != nullptr) {
    routingAckCb_(packetId, errorReason, ackFromNode != 0U ? ackFromNode : id_.meshtasticNodeId,
                  routingAckCtx_);
  }
}

void MeshService::handleMeshtasticRx(const radio::RadioPacket& pkt) {
  if (pkt.len <= core::meshtastic::kHeaderSize) return;
  core::meshtastic::PacketHeader hdr{};
  if (!core::meshtastic::decodeHeader(pkt.data, pkt.len, hdr)) return;
  if (hdr.from == id_.meshtasticNodeId) {
    // Official Meshtastic Implicit ACK: a neighbor/repeater rebroadcasted our own packet!
    for (size_t i = 0; i < kPendingMtTxCap; ++i) {
      if (pendingMtTx_[i].active && pendingMtTx_[i].packetId == hdr.id) {
        Serial.printf("[MESH ACK] Implicit rebroadcast ACK id=0x%08lx relay=0x%02X rssi=%.0f\n",
                      static_cast<unsigned long>(hdr.id), static_cast<unsigned>(hdr.relayNode),
                      static_cast<double>(pkt.rssiDbm));
        resolveMeshtasticTx(hdr.id, 0U, id_.meshtasticNodeId);
        break;
      }
    }
    return;
  }

  const bool ok = core::meshtastic::decodePacket(pkt.data, pkt.len, id_.meshtasticNodeId,
                                                 id_.x25519Priv, peers_, peerCount_, channels_,
                                                 channelCount_, meshDecScratch_);
  Serial.printf("[MESH RAW] from=!%08lx to=!%08lx id=0x%08lx ch=0x%02X len=%u dec=%d port=%u\n",
                static_cast<unsigned long>(hdr.from), static_cast<unsigned long>(hdr.to),
                static_cast<unsigned long>(hdr.id), hdr.channelHash, pkt.len, ok ? 1 : 0,
                ok ? static_cast<unsigned>(meshDecScratch_.port) : 0U);
  if (!ok) {
    // Record heard unknown channel hash (skip 0x00 PKI packets for other peers)
    if (hdr.channelHash != 0x00) {
      bool knownHash = false;
      for (size_t i = 0; i < channelCount_; ++i) {
        if (channels_[i].protocol == core::MeshProtocol::Meshtastic &&
            channels_[i].hashByte == hdr.channelHash) {
          knownHash = true;
          break;
        }
      }
      if (!knownHash) {
        recordHeardHash(core::MeshProtocol::Meshtastic, hdr.channelHash, pkt.rssiDbm);
        Serial.printf("[MESH HINT] unknown chHash=0x%02X from=!%08lx rssi=%.0f\n", hdr.channelHash,
                      static_cast<unsigned long>(hdr.from), static_cast<double>(pkt.rssiDbm));
      }
    }
    return;
  }

  if (isDuplicate(meshDecScratch_.header.from, meshDecScratch_.header.id)) return;

  // Optional RF -> MQTT gateway forwarding (only when packet carries OK to MQTT bit & not already via MQTT)
  if (mqttUplinkCb_ != nullptr && !meshDecScratch_.header.viaMqtt &&
      (meshDecScratch_.bitfield & core::meshtastic::kBitfieldOkToMqtt) != 0U) {
    const char* upCh = "LongFast";
    if (meshDecScratch_.pkiEncrypted) {
      upCh = "PKI";
    } else if (const auto* mch = findChannelById(meshDecScratch_.matchedChannelId);
               mch != nullptr && mch->name[0] != '\0') {
      upCh = mch->name;
    }
    mqttUplinkCb_(upCh, pkt.data, pkt.len, false, mqttUplinkCtx_);
  }

  const uint8_t hops = (meshDecScratch_.header.hopStart >= meshDecScratch_.header.hopLimit)
                           ? static_cast<uint8_t>(meshDecScratch_.header.hopStart -
                                                  meshDecScratch_.header.hopLimit)
                           : 0U;

  core::MeshPeer* peer = upsertPeer(core::MeshProtocol::Meshtastic, meshDecScratch_.header.from);
  peer->lastRssiDbm = pkt.rssiDbm;
  peer->lastSnrDb = pkt.snrDb;
  peer->lastHops = hops;
  peer->lastHeardSec = currentEpochSec();

  if (meshDecScratch_.port == core::meshtastic::PortNum::NodeInfo) {
    if (meshDecScratch_.longName[0] != '\0') {
      snprintf(peer->longName, sizeof(peer->longName), "%s", meshDecScratch_.longName);
    }
    if (meshDecScratch_.shortName[0] != '\0') {
      snprintf(peer->shortName, sizeof(peer->shortName), "%s", meshDecScratch_.shortName);
    }
    if (meshDecScratch_.hasPublicKey) {
      std::memcpy(peer->pubKey, meshDecScratch_.publicKey, 32);
      peer->hasPubKey = true;
    }
    dirtyPeers_ = true;
    Serial.printf("[MESH NODE] !%08lx %s (%s) pki=%d rssi=%.0f\n",
                  static_cast<unsigned long>(peer->nodeId), peer->longName, peer->shortName,
                  peer->hasPubKey ? 1 : 0, static_cast<double>(pkt.rssiDbm));
    if (peerUpdatedCb_ != nullptr) {
      peerUpdatedCb_(*peer, peerUpdatedCtx_);
    }
    // Politely reply with our NodeInfo when a peer requests discovery (rate-limited to 3 min)
    if (meshDecScratch_.wantResponse &&
        (meshDecScratch_.header.to == id_.meshtasticNodeId ||
         meshDecScratch_.header.to == core::meshtastic::kBroadcastAddr)) {
      const uint32_t nowMs = millis();
      if (lastAutoNodeInfoReplyMs_ == 0U || (nowMs - lastAutoNodeInfoReplyMs_) >= 180000U) {
        pendingNodeInfoReply_.active = true;
        pendingNodeInfoReply_.sendAtMs = nowMs + 1800U + (esp_random() % 1800U);
        pendingNodeInfoReply_.toNode = meshDecScratch_.header.from;
        pendingNodeInfoReply_.requestId = meshDecScratch_.header.id;
        pendingNodeInfoReply_.channelId = meshDecScratch_.matchedChannelId;
      }
    }
    ++revision_;
    return;
  }

  if (meshDecScratch_.port == core::meshtastic::PortNum::Position && meshDecScratch_.hasPosition) {
    peer->hasPosition = true;
    peer->latE7 = meshDecScratch_.latE7;
    peer->lonE7 = meshDecScratch_.lonE7;
    peer->altMeters = meshDecScratch_.altMeters;
    snprintf(peer->lastPreview, sizeof(peer->lastPreview), "Pos %.4f, %.4f",
             static_cast<double>(peer->latE7) / 1e7, static_cast<double>(peer->lonE7) / 1e7);
    dirtyPeers_ = true;
    Serial.printf("[MESH POS] !%08lx %s lat=%.5f lon=%.5f alt=%ldm\n",
                  static_cast<unsigned long>(peer->nodeId), peer->longName,
                  static_cast<double>(peer->latE7) / 1e7, static_cast<double>(peer->lonE7) / 1e7,
                  static_cast<long>(peer->altMeters));
    if (peerUpdatedCb_ != nullptr) {
      peerUpdatedCb_(*peer, peerUpdatedCtx_);
    }
    ++revision_;
    return;
  }

  if (meshDecScratch_.port == core::meshtastic::PortNum::Routing) {
    if (meshDecScratch_.header.to == id_.meshtasticNodeId && meshDecScratch_.requestId != 0) {
      resolveMeshtasticTx(meshDecScratch_.requestId, meshDecScratch_.routingError,
                          meshDecScratch_.header.from);
    }
    return;
  }

  if (meshDecScratch_.port == core::meshtastic::PortNum::PrivateApp &&
      meshDecScratch_.rawPayloadLen > 0) {
    if (rawDataCb_ != nullptr) {
      rawDataCb_(core::MeshProtocol::Meshtastic, meshDecScratch_.header.from,
                 meshDecScratch_.rawPayload, meshDecScratch_.rawPayloadLen, pkt.rssiDbm, pkt.snrDb,
                 hops, rawDataCtx_);
    }
    return;
  }

  if (meshDecScratch_.port == core::meshtastic::PortNum::TextMessage &&
      meshDecScratch_.text[0] != '\0') {
    const bool isDm = (meshDecScratch_.header.to == id_.meshtasticNodeId);
    const bool isChannel = (meshDecScratch_.header.to == core::meshtastic::kBroadcastAddr);
    if (!isDm && !isChannel) return;

    core::MeshMessage msg{};
    msg.protocol = core::MeshProtocol::Meshtastic;
    msg.isChannel = isChannel;
    msg.channelId = meshDecScratch_.matchedChannelId;
    msg.peerNodeId = meshDecScratch_.header.from;
    msg.packetId = meshDecScratch_.header.id;
    msg.timestampSec = currentEpochSec();
    msg.rssiDbm = pkt.rssiDbm;
    msg.snrDb = pkt.snrDb;
    msg.hops = hops;
    msg.outgoing = false;
    msg.pkiEncrypted = meshDecScratch_.pkiEncrypted;
    copyStr(msg.senderName, peer->longName);
    copyStr(msg.text, meshDecScratch_.text);
    appendMessage(msg);

    if (isChannel) {
      core::MeshChannel* ch = findChannelMut(msg.channelId);
      if (ch != nullptr) {
        ++ch->unread;
        ch->lastActivitySec = msg.timestampSec;
        char prefix[12]{};
        snprintf(prefix, sizeof(prefix), "%.8s: ", peer->shortName);
        formatPreview(ch->lastPreview, prefix, msg.text);
      }
    } else {
      ++peer->unread;
      copyStr(peer->lastPreview, msg.text);
      if (meshDecScratch_.header.wantAck && !radio_->metrics().listenOnly) {
        pendingAck_.active = true;
        pendingAck_.sendAtMs = millis() + 200U;
        pendingAck_.toNode = meshDecScratch_.header.from;
        pendingAck_.requestId = meshDecScratch_.header.id;
        pendingAck_.channelId = msg.channelId;
      }
    }

    Serial.printf("[MESH MSG] %s from=%s (%s): %s\n", isChannel ? "CH" : "DM", msg.senderName,
                  msg.pkiEncrypted ? "PKI" : "CTR", msg.text);
    if (msgCb_ != nullptr) {
      msgCb_(msg, msgCtx_);
    }
    return;
  }

  Serial.printf("[MESH PKT] port=%u from=!%08lx hops=%u rssi=%.0f\n",
                static_cast<unsigned>(meshDecScratch_.port),
                static_cast<unsigned long>(peer->nodeId), hops, static_cast<double>(pkt.rssiDbm));
  ++revision_;
}

bool MeshService::handleMeshtasticMqttRx(const core::mqtt::ServiceEnvelopeParsed& env) {
  if (!initialized_ || !env.valid || env.from == 0U) return false;

  // Own packet echoed back by broker -> implicit MQTT delivery confirmation (matches official MQTT.cpp)
  if (env.from == id_.meshtasticNodeId) {
    for (size_t i = 0; i < kPendingMtTxCap; ++i) {
      if (pendingMtTx_[i].active && pendingMtTx_[i].packetId == env.id) {
        Serial.printf("[MQTT ACK] Broker echo ACK id=0x%08lx ch=%s\n",
                      static_cast<unsigned long>(env.id), env.channelId);
        resolveMeshtasticTx(env.id, 0U, id_.meshtasticNodeId);
        break;
      }
    }
    return false;
  }

  if (env.id != 0U && isDuplicate(env.from, env.id)) {
    return false;
  }

  // Match channel by name first (ServiceEnvelope.channel_id), then hash fallback
  const bool isPkiTopic = (std::strcmp(env.channelId, "PKI") == 0) || env.pkiEncrypted;
  const core::MeshChannel* namedCh = nullptr;
  if (!isPkiTopic && env.channelId[0] != '\0') {
    for (size_t i = 0; i < channelCount_; ++i) {
      if (channels_[i].protocol == core::MeshProtocol::Meshtastic &&
          std::strcmp(channels_[i].name, env.channelId) == 0) {
        namedCh = &channels_[i];
        break;
      }
    }
  }

  meshDecScratch_ = core::meshtastic::DecodedPacket{};
  bool decodedOk = false;

  if (env.hasEncrypted && env.encryptedLen > 0U &&
      (core::meshtastic::kHeaderSize + env.encryptedLen) <= sizeof(mqttRxWire_)) {
    core::meshtastic::PacketHeader hdr{};
    hdr.to = env.to;
    hdr.from = env.from;
    hdr.id = env.id;
    hdr.hopLimit = env.hopLimit;
    hdr.hopStart = env.hopStart;
    hdr.wantAck = env.wantAck;
    hdr.viaMqtt = true;
    hdr.channelHash = isPkiTopic ? 0U : (namedCh != nullptr ? namedCh->hashByte : env.channelHash);
    core::meshtastic::encodeHeader(hdr, mqttRxWire_);
    std::memcpy(mqttRxWire_ + core::meshtastic::kHeaderSize, env.encrypted, env.encryptedLen);
    const size_t wireLen = core::meshtastic::kHeaderSize + env.encryptedLen;
    if (namedCh != nullptr && !isPkiTopic) {
      decodedOk = core::meshtastic::decodePacket(mqttRxWire_, wireLen, id_.meshtasticNodeId,
                                                 id_.x25519Priv, peers_, peerCount_, namedCh, 1,
                                                 meshDecScratch_);
    }
    if (!decodedOk) {
      decodedOk = core::meshtastic::decodePacket(mqttRxWire_, wireLen, id_.meshtasticNodeId,
                                                 id_.x25519Priv, peers_, peerCount_, channels_,
                                                 channelCount_, meshDecScratch_);
    }
  } else if (env.hasDecoded && env.decodedLen > 0U) {
    meshDecScratch_.header.to = env.to;
    meshDecScratch_.header.from = env.from;
    meshDecScratch_.header.id = env.id;
    meshDecScratch_.header.hopLimit = env.hopLimit;
    meshDecScratch_.header.hopStart = env.hopStart;
    meshDecScratch_.header.wantAck = env.wantAck;
    meshDecScratch_.header.viaMqtt = true;
    meshDecScratch_.header.channelHash = namedCh != nullptr ? namedCh->hashByte : env.channelHash;
    if (core::meshtastic::detail::decodeDataPb(env.decodedData, env.decodedLen, meshDecScratch_)) {
      meshDecScratch_.decrypted = true;
      meshDecScratch_.matchedChannelId = namedCh != nullptr ? namedCh->id : 0U;
      decodedOk = true;
    }
  }

  if (!decodedOk) return false;

  const uint8_t hops = (meshDecScratch_.header.hopStart >= meshDecScratch_.header.hopLimit)
                           ? static_cast<uint8_t>(meshDecScratch_.header.hopStart -
                                                  meshDecScratch_.header.hopLimit)
                           : 0U;
  const float rssiDbm = (env.rxRssi < 0 && env.rxRssi > -150) ? static_cast<float>(env.rxRssi)
                                                              : -95.0f;
  const float snrDb = env.rxSnr;

  core::MeshPeer* peer = upsertPeer(core::MeshProtocol::Meshtastic, meshDecScratch_.header.from);
  peer->lastRssiDbm = rssiDbm;
  peer->lastSnrDb = snrDb;
  peer->lastHops = hops;
  peer->lastHeardSec = currentEpochSec();

  if (meshDecScratch_.port == core::meshtastic::PortNum::NodeInfo) {
    if (meshDecScratch_.longName[0] != '\0') {
      snprintf(peer->longName, sizeof(peer->longName), "%s", meshDecScratch_.longName);
    }
    if (meshDecScratch_.shortName[0] != '\0') {
      snprintf(peer->shortName, sizeof(peer->shortName), "%s", meshDecScratch_.shortName);
    }
    if (meshDecScratch_.hasPublicKey) {
      std::memcpy(peer->pubKey, meshDecScratch_.publicKey, 32);
      peer->hasPubKey = true;
    }
    dirtyPeers_ = true;
    if (peerUpdatedCb_ != nullptr) {
      peerUpdatedCb_(*peer, peerUpdatedCtx_);
    }
    ++revision_;
    return true;
  }

  if (meshDecScratch_.port == core::meshtastic::PortNum::Position && meshDecScratch_.hasPosition) {
    peer->hasPosition = true;
    peer->latE7 = meshDecScratch_.latE7;
    peer->lonE7 = meshDecScratch_.lonE7;
    peer->altMeters = meshDecScratch_.altMeters;
    snprintf(peer->lastPreview, sizeof(peer->lastPreview), "Pos %.4f, %.4f",
             static_cast<double>(peer->latE7) / 1e7, static_cast<double>(peer->lonE7) / 1e7);
    dirtyPeers_ = true;
    if (peerUpdatedCb_ != nullptr) {
      peerUpdatedCb_(*peer, peerUpdatedCtx_);
    }
    ++revision_;
    return true;
  }

  if (meshDecScratch_.port == core::meshtastic::PortNum::Routing) {
    if (meshDecScratch_.header.to == id_.meshtasticNodeId && meshDecScratch_.requestId != 0U) {
      resolveMeshtasticTx(meshDecScratch_.requestId, meshDecScratch_.routingError,
                          meshDecScratch_.header.from);
    }
    return true;
  }

  if (meshDecScratch_.port == core::meshtastic::PortNum::TextMessage &&
      meshDecScratch_.text[0] != '\0') {
    const bool isDm = (meshDecScratch_.header.to == id_.meshtasticNodeId);
    const bool isChannel = (meshDecScratch_.header.to == core::meshtastic::kBroadcastAddr);
    if (!isDm && !isChannel) return false;

    core::MeshMessage msg{};
    msg.protocol = core::MeshProtocol::Meshtastic;
    msg.isChannel = isChannel;
    msg.channelId = (namedCh != nullptr) ? namedCh->id : meshDecScratch_.matchedChannelId;
    msg.viaMqtt = true;
    msg.peerNodeId = meshDecScratch_.header.from;
    msg.packetId = meshDecScratch_.header.id;
    msg.timestampSec = currentEpochSec();
    msg.rssiDbm = rssiDbm;
    msg.snrDb = snrDb;
    msg.hops = hops;
    msg.outgoing = false;
    msg.pkiEncrypted = meshDecScratch_.pkiEncrypted;
    copyStr(msg.senderName, peer->longName);
    copyStr(msg.text, meshDecScratch_.text);
    appendMessage(msg);

    if (isChannel) {
      core::MeshChannel* ch = findChannelMut(msg.channelId);
      if (ch != nullptr) {
        ++ch->unread;
        ch->lastActivitySec = msg.timestampSec;
        char prefix[12]{};
        snprintf(prefix, sizeof(prefix), "%.8s: ", peer->shortName);
        formatPreview(ch->lastPreview, prefix, msg.text);
      }
    } else {
      ++peer->unread;
      copyStr(peer->lastPreview, msg.text);
    }

    Serial.printf("[MQTT MSG] %s[%s] from=%s: %s\n", isChannel ? "CH" : "DM", env.channelId,
                  msg.senderName, msg.text);
    if (msgCb_ != nullptr) {
      msgCb_(msg, msgCtx_);
    }
    return true;
  }

  ++revision_;
  return true;
}

core::Error MeshService::sendChannelMessage(uint8_t channelId,
                                            const char* text,
                                            uint32_t externalPacketId,
                                            bool wantAck) {
  if (!initialized_ || radio_ == nullptr) return core::Error::NotInitialized;
  if (text == nullptr || text[0] == '\0') return core::Error::InvalidArg;
  core::MeshChannel* ch = findChannelMut(channelId);
  if (ch == nullptr) return core::Error::NotFound;

  size_t wireLen = 0;
  uint32_t pktId = 0;
  if (ch->protocol == core::MeshProtocol::Meshtastic) {
    pktId = (externalPacketId != 0U) ? externalPacketId : nextPacketId();
    const uint32_t mtBitfield =
        radio_->okToMqtt() ? core::meshtastic::kBitfieldOkToMqtt : 0U;
    wireLen = core::meshtastic::encodeTextPacket(
        id_.meshtasticNodeId, core::meshtastic::kBroadcastAddr, pktId, *ch, text, wantAck, txWire_,
        sizeof(txWire_), mtBitfield);
  } else {
    pktId = currentEpochSec();
    wireLen = core::meshcore::encodeGrpTxtPacket(*ch, pktId, bsp_->settings().nodeName, text,
                                                 txWire_, sizeof(txWire_));
  }
  if (wireLen == 0) return core::Error::InvalidArg;

  const core::Error err = radio_->transmit(txWire_, wireLen);
  if (err != core::Error::Ok) return err;

  const auto& rc = radio_->config();
  const auto est = core::computeLinkBudget(rc.bwHz, rc.sf, rc.crDenom, rc.txPowerDbm,
                                           rc.preambleLen, wireLen, rc.crcEnabled);

  core::MeshMessage msg{};
  msg.protocol = ch->protocol;
  msg.isChannel = true;
  msg.channelId = ch->id;
  msg.packetId = pktId;
  msg.timestampSec = currentEpochSec();
  msg.airtimeMs = static_cast<uint16_t>(est.airtimeMs);
  msg.outgoing = true;
  copyStr(msg.senderName, bsp_->settings().nodeName);
  copyStr(msg.text, text);
  appendMessage(msg);
  pendingTxMsgSeq_ = nextSeqId_ - 1U;
  if (ch->protocol == core::MeshProtocol::Meshtastic) {
    trackMeshtasticTx(pktId, pendingTxMsgSeq_, wantAck, txWire_, wireLen);
    if (mqttUplinkCb_ != nullptr) {
      mqttUplinkCb_(ch->name, txWire_, wireLen, true, mqttUplinkCtx_);
    }
  }

  ch->lastActivitySec = msg.timestampSec;
  formatPreview(ch->lastPreview, "You: ", text);
  return core::Error::Ok;
}

core::Error MeshService::sendDirectMessage(uint32_t peerNodeId,
                                           const char* text,
                                           uint32_t externalPacketId,
                                           bool wantAck) {
  if (!initialized_ || radio_ == nullptr) return core::Error::NotInitialized;
  if (text == nullptr || text[0] == '\0') return core::Error::InvalidArg;

  core::MeshPeer* peer = upsertPeer(activeProtocol(), peerNodeId);
  uint32_t pktId = 0;
  size_t wireLen = 0;
  bool usedPki = false;

  if (peer->protocol == core::MeshProtocol::Meshtastic) {
    pktId = (externalPacketId != 0U) ? externalPacketId : nextPacketId();
    const uint32_t mtBitfield =
        radio_->okToMqtt() ? core::meshtastic::kBitfieldOkToMqtt : 0U;
    if (peer->hasPubKey) {
      const uint32_t extraNonce = esp_random();
      wireLen = core::meshtastic::encodePkiTextPacket(
          id_.meshtasticNodeId, peerNodeId, pktId, extraNonce, id_.x25519Priv, peer->pubKey, text,
          wantAck, txWire_, sizeof(txWire_), mtBitfield);
      usedPki = (wireLen > 0);
    }
    if (!usedPki) {
      const core::MeshChannel* defCh = findChannelById(0);
      if (defCh == nullptr) return core::Error::NotFound;
      wireLen = core::meshtastic::encodeTextPacket(id_.meshtasticNodeId, peerNodeId, pktId, *defCh,
                                                   text, wantAck, txWire_, sizeof(txWire_),
                                                   mtBitfield);
    }
  } else {
    if (!peer->hasPubKey) return core::Error::NotFound;
    uint32_t expectedAck = 0;
    wireLen = core::meshcore::encodeTxtMsgPacket(id_.ed25519Scalar, id_.ed25519Pub, peer->pubKey,
                                                 currentEpochSec(), 0, text, txWire_,
                                                 sizeof(txWire_), &expectedAck);
    pktId = expectedAck;
    usedPki = true;
  }
  if (wireLen == 0) return core::Error::InvalidArg;

  const core::Error err = radio_->transmit(txWire_, wireLen);
  if (err != core::Error::Ok) return err;

  const auto& rc = radio_->config();
  const auto est = core::computeLinkBudget(rc.bwHz, rc.sf, rc.crDenom, rc.txPowerDbm,
                                           rc.preambleLen, wireLen, rc.crcEnabled);

  core::MeshMessage msg{};
  msg.protocol = peer->protocol;
  msg.isChannel = false;
  msg.peerNodeId = peerNodeId;
  msg.packetId = pktId;
  msg.timestampSec = currentEpochSec();
  msg.airtimeMs = static_cast<uint16_t>(est.airtimeMs);
  msg.outgoing = true;
  msg.pkiEncrypted = usedPki;
  copyStr(msg.senderName, bsp_->settings().nodeName);
  copyStr(msg.text, text);
  appendMessage(msg);
  pendingTxMsgSeq_ = nextSeqId_ - 1U;
  if (peer->protocol == core::MeshProtocol::Meshtastic) {
    trackMeshtasticTx(pktId, pendingTxMsgSeq_, wantAck, txWire_, wireLen);
    if (mqttUplinkCb_ != nullptr) {
      const char* upCh = usedPki ? "PKI" : "LongFast";
      if (!usedPki) {
        if (const auto* defCh = findChannelById(0); defCh != nullptr && defCh->name[0] != '\0') {
          upCh = defCh->name;
        }
      }
      mqttUplinkCb_(upCh, txWire_, wireLen, true, mqttUplinkCtx_);
    }
  }

  formatPreview(peer->lastPreview, "You: ", text);
  return core::Error::Ok;
}

core::Error MeshService::sendAnnounce() {
  if (!initialized_ || radio_ == nullptr) return core::Error::NotInitialized;
  syncDefaultMeshtasticChannel();
  if (activeProtocol() == core::MeshProtocol::MeshCore) {
    bool hasPos = false;
    int32_t latE7 = 0;
    int32_t lonE7 = 0;
    if (posProvider_ != nullptr) {
      core::PositionSample ps{};
      if (posProvider_(ps, posCtx_) && ps.valid) {
        hasPos = true;
        latE7 = ps.latE7;
        lonE7 = ps.lonE7;
      }
    }
    const size_t wireLen = core::meshcore::encodeAdvertPacket(
        id_.ed25519Seed, id_.ed25519Pub, currentEpochSec(), core::meshcore::NodeRole::Chat,
        bsp_->settings().nodeName, hasPos, latE7, lonE7, txWire_, sizeof(txWire_));
    if (wireLen == 0) return core::Error::InvalidArg;
    return radio_->transmit(txWire_, wireLen);
  }
  const core::MeshChannel* defCh = findChannelById(0);
  if (defCh == nullptr) return core::Error::NotFound;

  char shortName[5]{};
  formatShortName(shortName);
  const uint32_t mtBitfield = radio_->okToMqtt() ? core::meshtastic::kBitfieldOkToMqtt : 0U;
  const size_t wireLen = core::meshtastic::encodeNodeInfoPacket(
      id_.meshtasticNodeId, nextPacketId(), *defCh, bsp_->settings().nodeName, shortName,
      id_.x25519Pub, txWire_, sizeof(txWire_), true, core::meshtastic::kBroadcastAddr, 0,
      mtBitfield);
  if (wireLen == 0) return core::Error::InvalidArg;
  const core::Error txErr = radio_->transmit(txWire_, wireLen);
  if (txErr == core::Error::Ok && mqttUplinkCb_ != nullptr) {
    mqttUplinkCb_(defCh->name, txWire_, wireLen, true, mqttUplinkCtx_);
  }
  return txErr;
}

core::Error MeshService::sendPosition(int32_t latE7,
                                      int32_t lonE7,
                                      int32_t altMeters,
                                      uint32_t epochSec) {
  if (!initialized_ || radio_ == nullptr) return core::Error::NotInitialized;
  syncDefaultMeshtasticChannel();

  const uint32_t ts = (epochSec > 1700000000U) ? epochSec : currentEpochSec();
  if (activeProtocol() == core::MeshProtocol::MeshCore) {
    const size_t wireLen = core::meshcore::encodeAdvertPacket(
        id_.ed25519Seed, id_.ed25519Pub, ts, core::meshcore::NodeRole::Chat,
        bsp_->settings().nodeName, true, latE7, lonE7, txWire_, sizeof(txWire_));
    if (wireLen == 0) return core::Error::InvalidArg;
    return radio_->transmit(txWire_, wireLen);
  }

  const core::MeshChannel* defCh = findChannelById(0);
  if (defCh == nullptr) return core::Error::NotFound;
  const uint32_t mtBitfield = radio_->okToMqtt() ? core::meshtastic::kBitfieldOkToMqtt : 0U;
  const size_t wireLen = core::meshtastic::encodePositionPacket(
      id_.meshtasticNodeId, nextPacketId(), *defCh, latE7, lonE7, altMeters, ts, txWire_,
      sizeof(txWire_), mtBitfield);
  if (wireLen == 0) return core::Error::InvalidArg;
  const core::Error txErr = radio_->transmit(txWire_, wireLen);
  if (txErr == core::Error::Ok && mqttUplinkCb_ != nullptr) {
    mqttUplinkCb_(defCh->name, txWire_, wireLen, true, mqttUplinkCtx_);
  }
  return txErr;
}

void MeshService::handleTxDone(uint32_t airtimeMs, bool ok) {
  const uint32_t seq = pendingTxMsgSeq_;
  if (seq != 0) {
    for (size_t i = 0; i < msgCount_; ++i) {
      const size_t idx = (msgHead_ + kMaxMessages - msgCount_ + i) % kMaxMessages;
      if (messages_[idx].seqId == seq) {
        messages_[idx].airtimeMs = static_cast<uint16_t>(airtimeMs > 65535U ? 65535U : airtimeMs);
        if (!ok) messages_[idx].failed = true;
        dirtyMessages_ = true;
        ++revision_;
        break;
      }
    }
    pendingTxMsgSeq_ = 0;

    for (size_t i = 0; i < kPendingMtTxCap; ++i) {
      auto& e = pendingMtTx_[i];
      if (!e.active || e.msgSeqId != seq) continue;
      e.txDone = true;
      if (!ok) {
        resolveMeshtasticTx(e.packetId, 4U /* NO_INTERFACE */, id_.meshtasticNodeId);
      } else if (!e.wantAck) {
        resolveMeshtasticTx(e.packetId, 0U /* NONE */, id_.meshtasticNodeId);
      } else {
        e.nextActionMs = millis() + 6500U;
      }
      break;
    }
  }
}

void MeshService::tick(uint32_t nowMs) {
  if (!initialized_) return;

  if (radio_ != nullptr) {
    const auto& rc = radio_->config();
    if (rc.profile != lastRadioProfile_ || rc.preset != lastRadioPreset_ ||
        rc.sf != lastRadioSf_ || rc.bwHz != lastRadioBw_) {
      lastRadioProfile_ = rc.profile;
      lastRadioPreset_ = rc.preset;
      lastRadioSf_ = rc.sf;
      lastRadioBw_ = rc.bwHz;
      syncDefaultMeshtasticChannel();
      ++revision_;
    }
  }

  if (pendingAck_.active && static_cast<int32_t>(nowMs - pendingAck_.sendAtMs) >= 0) {
    pendingAck_.active = false;
    if (radio_ != nullptr && !radio_->metrics().transmitting && !radio_->metrics().listenOnly) {
      const core::MeshChannel* ch = findChannelById(pendingAck_.channelId);
      if (ch == nullptr) ch = findChannelById(0);
      if (ch != nullptr) {
        const uint32_t mtBitfield =
            radio_->okToMqtt() ? core::meshtastic::kBitfieldOkToMqtt : 0U;
        const size_t n = core::meshtastic::encodeAckPacket(
            id_.meshtasticNodeId, pendingAck_.toNode, nextPacketId(), pendingAck_.requestId, *ch,
            txWire_, sizeof(txWire_), mtBitfield);
        if (n > 0) {
          radio_->transmit(txWire_, n);
        }
      }
    }
  }

  if (pendingMcAck_.active && static_cast<int32_t>(nowMs - pendingMcAck_.sendAtMs) >= 0) {
    pendingMcAck_.active = false;
    if (radio_ != nullptr && !radio_->metrics().transmitting && !radio_->metrics().listenOnly) {
      const size_t n =
          core::meshcore::encodeAckPacket(pendingMcAck_.ackHash, txWire_, sizeof(txWire_));
      if (n > 0) {
        radio_->transmit(txWire_, n);
      }
    }
  }

  // Meshtastic reliable retransmit & MAX_RETRANSMIT resolution (prevents phone app hanging on "Sending...")
  for (size_t i = 0; i < kPendingMtTxCap; ++i) {
    auto& e = pendingMtTx_[i];
    if (!e.active || !e.wantAck) continue;
    if (static_cast<int32_t>(nowMs - e.nextActionMs) < 0) continue;
    if (e.retriesLeft > 0U) {
      if (radio_ != nullptr && !radio_->metrics().transmitting && !radio_->metrics().listenOnly) {
        --e.retriesLeft;
        e.nextActionMs = nowMs + 6500U;
        Serial.printf("[MESH TX] Retransmit id=0x%08lx (%u left)\n",
                      static_cast<unsigned long>(e.packetId), static_cast<unsigned>(e.retriesLeft));
        radio_->transmit(e.wire, e.wireLen);
        break;
      }
    } else {
      Serial.printf("[MESH ACK] MAX_RETRANSMIT timeout id=0x%08lx\n",
                    static_cast<unsigned long>(e.packetId));
      resolveMeshtasticTx(e.packetId, 5U /* MAX_RETRANSMIT */, id_.meshtasticNodeId);
    }
  }

  // Deferred polite NodeInfo reply when a peer requested discovery
  if (pendingNodeInfoReply_.active &&
      static_cast<int32_t>(nowMs - pendingNodeInfoReply_.sendAtMs) >= 0) {
    pendingNodeInfoReply_.active = false;
    if (radio_ != nullptr && activeProtocol() == core::MeshProtocol::Meshtastic &&
        !radio_->metrics().transmitting && !radio_->metrics().listenOnly) {
      const core::MeshChannel* ch = findChannelById(pendingNodeInfoReply_.channelId);
      if (ch == nullptr) ch = findChannelById(0);
      if (ch != nullptr) {
        char shortName[5]{};
        formatShortName(shortName);
        const uint32_t mtBitfield =
            radio_->okToMqtt() ? core::meshtastic::kBitfieldOkToMqtt : 0U;
        const size_t n = core::meshtastic::encodeNodeInfoPacket(
            id_.meshtasticNodeId, nextPacketId(), *ch, bsp_->settings().nodeName, shortName,
            id_.x25519Pub, txWire_, sizeof(txWire_), false, pendingNodeInfoReply_.toNode,
            pendingNodeInfoReply_.requestId, mtBitfield);
        if (n > 0) {
          lastAutoNodeInfoReplyMs_ = (nowMs == 0U) ? 1U : nowMs;
          radio_->transmit(txWire_, n);
        }
      }
    }
  }

  // Debounce message & peer persistence to LittleFS (at most once every 5 s)
  if ((dirtyMessages_ || dirtyPeers_) && (nowMs - lastMsgSaveMs_) >= 5000U) {
    lastMsgSaveMs_ = nowMs;
    flushPersistence();
  }
}

void MeshService::flushPersistence() {
  if (!initialized_) return;
  if (dirtyMessages_) {
    dirtyMessages_ = false;
    saveMessagesToFs();
  }
  if (dirtyPeers_) {
    dirtyPeers_ = false;
    savePeersToFs();
  }
}

void MeshService::loadChannelsFromFs() {
  if (!LittleFS.exists(kChannelsFile)) return;
  File f = LittleFS.open(kChannelsFile, "r");
  if (!f) return;
  FileHeader hdr{};
  if (f.read(reinterpret_cast<uint8_t*>(&hdr), sizeof(hdr)) == sizeof(hdr) &&
      hdr.magic == kStoreMagic && hdr.version == kStoreVersion && hdr.count <= kMaxChannels) {
    channelCount_ = 0;
    for (uint16_t i = 0; i < hdr.count; ++i) {
      core::MeshChannel ch{};
      if (f.read(reinterpret_cast<uint8_t*>(&ch), sizeof(ch)) == sizeof(ch)) {
        ch.unread = 0;
        channels_[channelCount_++] = ch;
      }
    }
  }
  f.close();
}

void MeshService::saveChannelsToFs() {
  if (!LittleFS.exists(kMeshDir)) {
    LittleFS.mkdir(kMeshDir);
  }
  File f = LittleFS.open(kChannelsFile, "w");
  if (!f) return;
  FileHeader hdr{kStoreMagic, kStoreVersion, static_cast<uint16_t>(channelCount_)};
  f.write(reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr));
  for (size_t i = 0; i < channelCount_; ++i) {
    f.write(reinterpret_cast<const uint8_t*>(&channels_[i]), sizeof(core::MeshChannel));
  }
  f.close();
}

void MeshService::loadPeersFromFs() {
  if (!LittleFS.exists(kPeersFile)) return;
  File f = LittleFS.open(kPeersFile, "r");
  if (!f) return;
  FileHeader hdr{};
  if (f.read(reinterpret_cast<uint8_t*>(&hdr), sizeof(hdr)) == sizeof(hdr) &&
      hdr.magic == kStoreMagic && hdr.version == kPeersStoreVersion && hdr.count <= kMaxPeers) {
    peerCount_ = 0;
    for (uint16_t i = 0; i < hdr.count; ++i) {
      core::MeshPeer p{};
      if (f.read(reinterpret_cast<uint8_t*>(&p), sizeof(p)) == sizeof(p)) {
        p.unread = 0;
        peers_[peerCount_++] = p;
      }
    }
  }
  f.close();
}

void MeshService::savePeersToFs() {
  if (!LittleFS.exists(kMeshDir)) {
    LittleFS.mkdir(kMeshDir);
  }
  File f = LittleFS.open(kPeersFile, "w");
  if (!f) return;
  FileHeader hdr{kStoreMagic, kPeersStoreVersion, static_cast<uint16_t>(peerCount_)};
  f.write(reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr));
  for (size_t i = 0; i < peerCount_; ++i) {
    f.write(reinterpret_cast<const uint8_t*>(&peers_[i]), sizeof(core::MeshPeer));
  }
  f.close();
}

void MeshService::loadMessagesFromFs() {
  if (!LittleFS.exists(kMessagesFile)) return;
  File f = LittleFS.open(kMessagesFile, "r");
  if (!f) return;
  FileHeader hdr{};
  if (f.read(reinterpret_cast<uint8_t*>(&hdr), sizeof(hdr)) == sizeof(hdr) &&
      hdr.magic == kStoreMagic && hdr.version == kStoreVersion && hdr.count <= kMaxMessages) {
    msgHead_ = 0;
    msgCount_ = 0;
    for (uint16_t i = 0; i < hdr.count; ++i) {
      core::MeshMessage m{};
      if (f.read(reinterpret_cast<uint8_t*>(&m), sizeof(m)) == sizeof(m)) {
        messages_[msgHead_] = m;
        msgHead_ = (msgHead_ + 1U) % kMaxMessages;
        ++msgCount_;
        if (m.seqId >= nextSeqId_) nextSeqId_ = m.seqId + 1U;
        if (m.isChannel) {
          core::MeshChannel* ch = findChannelMut(m.channelId);
          if (ch != nullptr) {
            ch->lastActivitySec = m.timestampSec;
            char prefix[24]{};
            snprintf(prefix, sizeof(prefix), "%.19s: ", m.outgoing ? "You" : m.senderName);
            formatPreview(ch->lastPreview, prefix, m.text);
          }
        } else {
          core::MeshPeer* p = upsertPeer(m.protocol, m.peerNodeId);
          if (p != nullptr) {
            formatPreview(p->lastPreview, m.outgoing ? "You: " : "", m.text);
          }
        }
      }
    }
  }
  f.close();
  dirtyPeers_ = false;
}

void MeshService::saveMessagesToFs() {
  if (!LittleFS.exists(kMeshDir)) {
    LittleFS.mkdir(kMeshDir);
  }
  File f = LittleFS.open(kMessagesFile, "w");
  if (!f) return;
  FileHeader hdr{kStoreMagic, kStoreVersion, static_cast<uint16_t>(msgCount_)};
  f.write(reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr));
  for (size_t i = 0; i < msgCount_; ++i) {
    const core::MeshMessage* m = messageAt(i);
    if (m != nullptr) {
      f.write(reinterpret_cast<const uint8_t*>(m), sizeof(core::MeshMessage));
    }
  }
  f.close();
}

}  // namespace lily::mesh
