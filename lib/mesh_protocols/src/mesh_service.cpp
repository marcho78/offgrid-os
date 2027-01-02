#include "lily/mesh/mesh_service.hpp"

#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <esp_random.h>
#include <sys/time.h>
#include "lily/core/crypto_primitives.hpp"
#include "lily/core/curve25519.hpp"
#include "lily/core/link_budget.hpp"
#include "lily/core/radio_regions.hpp"

namespace lily::mesh {

namespace {

constexpr const char* kNvsNs = "lilyos";
constexpr const char* kNvsIdKey = "mesh_id_v1";
constexpr const char* kNvsRnsIdKey = "rns_id_v1";
constexpr const char* kNvsRnsRelayKey = "rns_relay_v1";
constexpr const char* kNvsRnsGwKey = "rns_gw_v1";
constexpr const char* kNvsRnsAutoAnnKey = "rns_ann_min";
constexpr const char* kNvsRepeaterKey = "rep_v1";
constexpr const char* kNvsMtRoleKey = "mt_role";
constexpr const char* kMeshDir = "/mesh";
constexpr const char* kChannelsFile = "/mesh/channels.bin";
constexpr const char* kPeersFile = "/mesh/peers.bin";
constexpr const char* kRnsPeersFile = "/mesh/rns_peers.bin";
constexpr const char* kRnsAnnFile = "/mesh/rns_ann.bin";
constexpr const char* kMessagesFile = "/mesh/messages.bin";
constexpr uint32_t kStoreMagic = 0x4C4D5348U;  // "LMSH"
constexpr uint16_t kStoreVersion = 1;
constexpr uint16_t kPeersStoreVersion = 3;
constexpr uint16_t kPeersStoreVersionLegacy = 2;

struct StoredRnsIdentity {
  uint32_t magic = 0x524E5331U;  // "RNS1"
  uint16_t version = 1;
  uint8_t hasStamp = 0;
  uint8_t reserved = 0;
  uint8_t x25519Priv[32]{};
  uint8_t ed25519Seed[32]{};
  uint8_t destStamp[core::reticulum::kDestStampLen]{};
};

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
  loadOrCreateReticulumIdentity();
  loadRepeaterConfigFromNvs();
  dutyTracker_.reset(millis());
  if (repeaterCfg_.enabled) {
    if (repeaterCfg_.localAdvertIntervalMin > 0U) {
      nextLocalAdvertMs_ = millis() + 4500U;
    }
    if (repeaterCfg_.advertIntervalMin > 0U) {
      nextRepeaterAdvertMs_ = millis() + 12000U;
    }
  }
  packetIdCounter_ = esp_random();
  if (packetIdCounter_ == 0) {
    packetIdCounter_ = 0x1001U;
  }

  loadChannelsFromFs();
  ensureDefaultChannels();
  syncDefaultMeshtasticChannel();
  loadPeersFromFs();
  loadRnsPeersFromFs();
  loadRnsAnnCacheFromFs();
  // Prune any orphaned Reticulum peers in peers_[] that lack a matching key record in rnsPeers_[]
  {
    size_t outIdx = 0;
    bool pruned = false;
    for (size_t i = 0; i < peerCount_; ++i) {
      const auto& p = peers_[i];
      if (p.protocol == core::MeshProtocol::Reticulum && findRnsPeerByNodeId(p.nodeId) == nullptr &&
          !p.pinned && p.unread == 0U && p.lastPreview[0] == '\0') {
        pruned = true;
        continue;
      }
      if (outIdx != i) {
        peers_[outIdx] = peers_[i];
      }
      ++outIdx;
    }
    peerCount_ = outIdx;
    if (pruned) {
      dirtyPeers_ = true;
    }
  }
  loadMessagesFromFs();

  selectedThread_ = core::ThreadKey{activeProtocol(), true,
                                    (activeProtocol() == core::MeshProtocol::MeshCore) ? uint8_t{1}
                                                                                       : uint8_t{0},
                                    0};
  // Schedule polite initial Meshtastic NodeInfo (wantResponse=true) ~12s after boot so nearby nodes reply
  nextAutoMtAnnounceMs_ = millis() + 12000U;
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
  if (radio_ != nullptr) {
    if (radio_->config().profile == core::RadioProfile::MeshCore) {
      return core::MeshProtocol::MeshCore;
    }
    if (radio_->config().profile == core::RadioProfile::Reticulum) {
      return core::MeshProtocol::Reticulum;
    }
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
  const time_t nowT = std::time(nullptr);
  if (nowT >= 1700000000L) {
    return static_cast<uint32_t>(nowT);
  }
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

bool MeshService::setPeerPinned(core::MeshProtocol proto, uint32_t nodeId, bool pinned) {
  if (nodeId == 0U || nodeId == core::meshtastic::kBroadcastAddr) return false;
  core::MeshPeer* p = upsertPeer(proto, nodeId, false);
  if (p == nullptr) return false;
  if (p->pinned == pinned) return true;
  p->pinned = pinned;
  dirtyPeers_ = true;
  ++revision_;
  savePeersToFs();
  dirtyPeers_ = false;
  if (peerUpdatedCb_ != nullptr) {
    peerUpdatedCb_(*p, peerUpdatedCtx_);
  }
  return true;
}

core::MeshPeer* MeshService::upsertPeer(core::MeshProtocol proto,
                                        uint32_t nodeId,
                                        bool fromRawHeader) {
  for (size_t i = 0; i < peerCount_; ++i) {
    if (peers_[i].protocol == proto && peers_[i].nodeId == nodeId) {
      return &peers_[i];
    }
  }
  size_t slot = peerCount_;
  if (peerCount_ < kMaxPeers) {
    ++peerCount_;
  } else {
    // Tiered eviction (lowest tier evicted first, oldest lastHeardSec within tier):
    //   0 = anonymous undecrypted "Node XXXX" stub (no name, no PKI, no DM history, unpinned)
    //   1 = MeshCore relay/sensor infrastructure (unpinned, no unread)
    //   2 = named/PKI peer with no DM history (unpinned, no unread)
    //   3 = unpinned peer with DM history (no unread)
    //   4 = protected (pinned or unread > 0) — never evicted unless entire table is protected
    auto evictionTier = [this](const core::MeshPeer& p) -> uint8_t {
      if (p.pinned || p.unread > 0U) return 4U;
      if (core::isAnonymousPeerStub(p)) return 0U;
      if (p.protocol == core::MeshProtocol::Reticulum && p.lastPreview[0] == '\0' &&
          isReticulumPeerViaTcp(p.nodeId)) {
        return 1U;
      }
      if (p.protocol == core::MeshProtocol::MeshCore && (p.nodeRole == 2U || p.nodeRole == 4U)) {
        return 1U;
      }
      if (p.lastPreview[0] == '\0') return 2U;
      return 3U;
    };

    size_t bestSlot = kMaxPeers;
    uint8_t bestTier = 255U;
    uint32_t oldest = 0xFFFFFFFFU;
    for (size_t i = 0; i < kMaxPeers; ++i) {
      const uint8_t tier = evictionTier(peers_[i]);
      if (tier >= 4U) continue;
      if (tier < bestTier || (tier == bestTier && peers_[i].lastHeardSec < oldest)) {
        bestTier = tier;
        oldest = peers_[i].lastHeardSec;
        bestSlot = i;
      }
    }
    // Never let an undecrypted raw header evict a named, PKI-keyed, chatted, or pinned peer!
    if (fromRawHeader && bestTier > 0U) {
      return nullptr;
    }
    if (bestSlot >= kMaxPeers) {
      return nullptr;
    }
    slot = bestSlot;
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

core::Error MeshService::addMeshtasticChannelRaw(const char* name,
                                                 const uint8_t* expandedPsk,
                                                 size_t pskLen,
                                                 uint8_t* outId) {
  if (name == nullptr || name[0] == '\0') return core::Error::InvalidArg;
  if (pskLen != 0U && pskLen != 16U && pskLen != 32U) return core::Error::InvalidArg;
  if (pskLen > 0U && expandedPsk == nullptr) return core::Error::InvalidArg;

  core::MeshChannel ch{};
  ch.id = allocateChannelId();
  ch.protocol = core::MeshProtocol::Meshtastic;
  snprintf(ch.name, sizeof(ch.name), "%s", name);
  if (pskLen > 0U) {
    std::memcpy(ch.psk, expandedPsk, pskLen);
  }
  ch.pskLen = static_cast<uint8_t>(pskLen);
  ch.hashByte = core::meshtastic::computeChannelHash(ch.name, ch.psk, ch.pskLen);
  ch.isDefault = false;

  for (size_t i = 0; i < channelCount_; ++i) {
    if (channels_[i].protocol == ch.protocol && std::strcmp(channels_[i].name, ch.name) == 0 &&
        channels_[i].hashByte == ch.hashByte) {
      if (outId != nullptr) *outId = channels_[i].id;
      return core::Error::Ok;
    }
  }
  if (channelCount_ >= kMaxChannels) return core::Error::OutOfMemory;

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

void MeshService::appendMessage(const core::MeshMessage& msg, const MessageRoute* route) {
  core::MeshMessage stored = msg;
  stored.seqId = nextSeqId_++;
  messages_[msgHead_] = stored;
  msgRoutes_[msgHead_] = (route != nullptr) ? *route : MessageRoute{};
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

const MessageRoute* MeshService::messageRouteAt(size_t chronoIdx) const {
  if (chronoIdx >= msgCount_) return nullptr;
  const size_t start = (msgHead_ + kMaxMessages - msgCount_) % kMaxMessages;
  return &msgRoutes_[(start + chronoIdx) % kMaxMessages];
}

const MessageRoute* MeshService::messageRouteBySeq(uint32_t seqId) const {
  if (seqId == 0U) return nullptr;
  const size_t start = (msgHead_ + kMaxMessages - msgCount_) % kMaxMessages;
  for (size_t i = 0; i < msgCount_; ++i) {
    const size_t idx = (start + i) % kMaxMessages;
    if (messages_[idx].seqId == seqId) {
      return &msgRoutes_[idx];
    }
  }
  return nullptr;
}

const MessageRoute* MeshService::messageRouteByPacketId(uint32_t packetId) const {
  if (packetId == 0U) return nullptr;
  const size_t start = (msgHead_ + kMaxMessages - msgCount_) % kMaxMessages;
  for (size_t i = msgCount_; i > 0; --i) {
    const size_t idx = (start + i - 1U) % kMaxMessages;
    if (messages_[idx].packetId == packetId) {
      return &msgRoutes_[idx];
    }
  }
  return nullptr;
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

void MeshService::loadRepeaterConfigFromNvs() {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, true)) {
    repeaterCfg_ = core::defaultRepeaterConfig();
    mtClientRebroadcast_ = false;
    return;
  }
  core::RepeaterConfig raw{};
  if (prefs.isKey(kNvsRepeaterKey) &&
      prefs.getBytes(kNvsRepeaterKey, &raw, sizeof(raw)) == sizeof(raw)) {
    repeaterCfg_ = core::sanitizeRepeaterConfig(raw);
  } else {
    repeaterCfg_ = core::defaultRepeaterConfig();
  }
  mtClientRebroadcast_ = prefs.getBool(kNvsMtRoleKey, false);
  rnsLoRaRelay_ = prefs.getBool(kNvsRnsRelayKey, false);
  rnsGateway_ = prefs.getBool(kNvsRnsGwKey, false);
  rnsAutoAnnounceMin_ = core::reticulum::sanitizeRnsAutoAnnounceMin(
      prefs.getUShort(kNvsRnsAutoAnnKey, 0U));
  prefs.end();
  nextRnsAutoAnnounceMs_ =
      (rnsAutoAnnounceMin_ > 0U)
          ? (millis() + static_cast<uint32_t>(rnsAutoAnnounceMin_) * 60000UL)
          : 0U;
}

void MeshService::saveRepeaterConfigToNvs() const {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  prefs.putBytes(kNvsRepeaterKey, &repeaterCfg_, sizeof(repeaterCfg_));
  prefs.putBool(kNvsMtRoleKey, mtClientRebroadcast_);
  prefs.putBool(kNvsRnsRelayKey, rnsLoRaRelay_);
  prefs.putBool(kNvsRnsGwKey, rnsGateway_);
  prefs.putUShort(kNvsRnsAutoAnnKey, rnsAutoAnnounceMin_);
  prefs.end();
}

void MeshService::setRnsLoRaRelay(bool on, bool saveToNvs) {
  if (rnsLoRaRelay_ == on) return;
  rnsLoRaRelay_ = on;
  if (saveToNvs) {
    saveRepeaterConfigToNvs();
  }
  Serial.printf("[RNS] Multi-hop LoRa Transport Relay -> %s\n", on ? "ON" : "OFF");
  ++revision_;
}

void MeshService::setRnsGateway(bool on, bool saveToNvs) {
  if (rnsGateway_ == on) return;
  rnsGateway_ = on;
  if (!on) {
    for (size_t i = 0; i < kRnsGwPathReqCap; ++i) rnsGwPathReqs_[i].active = false;
    for (size_t i = 0; i < kRnsLinkRelayCap; ++i) rnsLinkRelays_[i].active = false;
  }
  if (saveToNvs) {
    saveRepeaterConfigToNvs();
  }
  Serial.printf("[RNS] Selective LoRa <-> TCP Gateway -> %s\n", on ? "ON" : "OFF");
  ++revision_;
}

void MeshService::setRnsAutoAnnounceMin(uint16_t mins, bool saveToNvs) {
  const uint16_t clean = core::reticulum::sanitizeRnsAutoAnnounceMin(mins);
  if (rnsAutoAnnounceMin_ == clean) return;
  rnsAutoAnnounceMin_ = clean;
  nextRnsAutoAnnounceMs_ =
      (clean > 0U) ? (millis() + static_cast<uint32_t>(clean) * 60000UL) : 0U;
  if (saveToNvs) {
    saveRepeaterConfigToNvs();
  }
  Serial.printf("[RNS] Auto-Announce interval -> %u min\n", static_cast<unsigned>(clean));
  ++revision_;
}

void MeshService::setMtClientRebroadcast(bool on, bool saveToNvs) {
  if (mtClientRebroadcast_ == on) return;
  mtClientRebroadcast_ = on;
  if (saveToNvs) {
    saveRepeaterConfigToNvs();
  }
  if (on && !repeaterCfg_.enabled) {
    relayDedup_.clear();
    dutyTracker_.reset(millis());
  } else if (!on && !repeaterCfg_.enabled) {
    for (size_t i = 0; i < kRelayQueueCap; ++i) {
      relayQueue_[i].active = false;
    }
  }
  Serial.printf("[MESH] Meshtastic role -> %s\n", on ? "CLIENT (Smart Relay)" : "CLIENT_MUTE");
  ++revision_;
}

size_t MeshService::repeaterNeighborCount() const {
  size_t c = 0;
  for (size_t i = 0; i < kMaxRepeaterNeighbors; ++i) {
    if (repeaterNeighbors_[i].active) ++c;
  }
  return c;
}

void MeshService::recordRepeaterNeighbor(const uint8_t pubKey[32],
                                         uint32_t advertTs,
                                         float snrDb) {
  if (pubKey == nullptr) return;
  size_t pick = kMaxRepeaterNeighbors;
  uint32_t oldest = 0xFFFFFFFFU;
  for (size_t i = 0; i < kMaxRepeaterNeighbors; ++i) {
    if (repeaterNeighbors_[i].active && std::memcmp(repeaterNeighbors_[i].pubKey, pubKey, 32) == 0) {
      pick = i;
      break;
    }
    if (!repeaterNeighbors_[i].active) {
      pick = i;
      oldest = 0;
    } else if (repeaterNeighbors_[i].heardSec < oldest) {
      oldest = repeaterNeighbors_[i].heardSec;
      pick = i;
    }
  }
  if (pick >= kMaxRepeaterNeighbors) return;
  auto& nb = repeaterNeighbors_[pick];
  nb.active = true;
  std::memcpy(nb.pubKey, pubKey, 32);
  nb.advertTs = advertTs;
  nb.heardSec = currentEpochSec();
  int32_t q = static_cast<int32_t>(snrDb * 4.0f);
  if (q < -128) q = -128;
  if (q > 127) q = 127;
  nb.snrQ4 = static_cast<int8_t>(q);
}

bool MeshService::enqueueRepeaterTx(const uint8_t* wire, size_t len, bool isDirect, uint32_t delayMs) {
  if (wire == nullptr || len == 0 || len > 255U || radio_ == nullptr) return false;
  const auto& rc = radio_->config();
  const auto budget = core::computeLinkBudget(rc.bwHz, rc.sf, rc.crDenom, rc.txPowerDbm,
                                              rc.preambleLen, len, rc.crcEnabled);
  const uint32_t estAirMs =
      budget.airtimeMs > 10.0f ? static_cast<uint32_t>(budget.airtimeMs + 1.0f) : 25U;
  const uint32_t now = millis();
  if (!dutyTracker_.canTransmit(now, estAirMs, repeaterCfg_.maxDutyCyclePct)) {
    ++repeaterStats_.droppedDuty;
    return false;
  }
  size_t slot = kRelayQueueCap;
  for (size_t i = 0; i < kRelayQueueCap; ++i) {
    if (!relayQueue_[i].active) {
      slot = i;
      break;
    }
  }
  if (slot == kRelayQueueCap && isDirect) {
    for (size_t i = 0; i < kRelayQueueCap; ++i) {
      if (relayQueue_[i].active && !relayQueue_[i].isDirect) {
        slot = i;
        break;
      }
    }
  }
  if (slot == kRelayQueueCap) {
    ++repeaterStats_.droppedQueue;
    return false;
  }
  auto& q = relayQueue_[slot];
  q.active = true;
  q.isDirect = isDirect;
  q.sendAtMs = now + delayMs;
  q.estAirtimeMs = estAirMs;
  q.dedupKey = 0;
  q.wireLen = len;
  std::memcpy(q.wire, wire, len);
  return true;
}

core::Error MeshService::setRepeaterConfig(const core::RepeaterConfig& cfg, bool saveToNvs) {
  const bool wasEnabled = repeaterCfg_.enabled;
  repeaterCfg_ = core::sanitizeRepeaterConfig(cfg);
  if (saveToNvs) {
    saveRepeaterConfigToNvs();
  }
  const uint32_t now = millis();
  if (repeaterCfg_.enabled && !wasEnabled) {
    relayDedup_.clear();
    dutyTracker_.reset(now);
    nextLocalAdvertMs_ = (repeaterCfg_.localAdvertIntervalMin > 0U) ? (now + 5000U) : 0U;
    nextRepeaterAdvertMs_ = (repeaterCfg_.advertIntervalMin > 0U) ? (now + 900U) : 0U;
    Serial.printf("[REPEATER] ON (MC=%d MT=%d maxHops=%u loop=%u duty=%u%% local=%um flood=%um)\n",
                  repeaterCfg_.relayMeshCore ? 1 : 0, repeaterCfg_.relayMeshtastic ? 1 : 0,
                  static_cast<unsigned>(repeaterCfg_.maxFloodHops),
                  static_cast<unsigned>(repeaterCfg_.loopDetect),
                  static_cast<unsigned>(repeaterCfg_.maxDutyCyclePct),
                  static_cast<unsigned>(repeaterCfg_.localAdvertIntervalMin),
                  static_cast<unsigned>(repeaterCfg_.advertIntervalMin));
  } else if (!repeaterCfg_.enabled && wasEnabled) {
    for (size_t i = 0; i < kRelayQueueCap; ++i) {
      relayQueue_[i].active = false;
    }
    nextLocalAdvertMs_ = 0U;
    nextRepeaterAdvertMs_ = 0U;
    Serial.println("[REPEATER] OFF");
  } else if (repeaterCfg_.enabled) {
    nextLocalAdvertMs_ = (repeaterCfg_.localAdvertIntervalMin == 0U)
                             ? 0U
                             : (nextLocalAdvertMs_ == 0U
                                    ? now + static_cast<uint32_t>(repeaterCfg_.localAdvertIntervalMin) * 60000UL
                                    : nextLocalAdvertMs_);
    nextRepeaterAdvertMs_ = (repeaterCfg_.advertIntervalMin == 0U)
                                ? 0U
                                : (nextRepeaterAdvertMs_ == 0U
                                       ? now + static_cast<uint32_t>(repeaterCfg_.advertIntervalMin) * 60000UL
                                       : nextRepeaterAdvertMs_);
  }
  ++revision_;
  return core::Error::Ok;
}

void MeshService::resetRepeaterStats() {
  repeaterStats_ = core::RepeaterStats{};
  dutyTracker_.reset(millis());
  ++revision_;
}

bool MeshService::handleRepeaterServerRx(const radio::RadioPacket& pkt) {
  if (!repeaterCfg_.enabled || !repeaterCfg_.relayMeshCore || radio_ == nullptr ||
      radio_->metrics().listenOnly) {
    return false;
  }
  core::meshcore::FrameView fv{};
  if (!core::meshcore::parseFrame(pkt.data, pkt.len, fv) || fv.payload == nullptr ||
      fv.payloadLen < 2U) {
    return false;
  }
  namespace rep = core::repeater;
  const uint32_t nowSec = currentEpochSec();

  // 1. PAYLOAD_TYPE_ANON_REQ (0x07): Remote Admin/Guest Login & Anon Info Requests
  if (fv.payloadType == core::meshcore::PayloadType::AnonReq && fv.payload[0] == id_.ed25519Pub[0]) {
    uint8_t senderPub[32]{};
    uint8_t sharedSecret[32]{};
    uint8_t plain[160]{};
    const size_t ptLen = rep::decryptMeshCoreAnonReq(
        fv.payload, fv.payloadLen, id_.ed25519Scalar, id_.ed25519Pub, senderPub, sharedSecret, plain,
        sizeof(plain));
    if (ptLen < 5U) return false;

    const uint32_t senderTs = static_cast<uint32_t>(plain[0]) |
                              (static_cast<uint32_t>(plain[1]) << 8) |
                              (static_cast<uint32_t>(plain[2]) << 16) |
                              (static_cast<uint32_t>(plain[3]) << 24);
    plain[ptLen < sizeof(plain) ? ptLen : sizeof(plain) - 1U] = '\0';

    uint8_t replyBuf[160]{};
    size_t replyLen = 0;

    if (plain[4] == 0 || plain[4] >= 0x20) {
      // Login request: check existing ACL or admin/guest passwords
      const char* pass = reinterpret_cast<const char*>(plain + 4);
      RepeaterClient* cli = nullptr;
      for (size_t i = 0; i < kMaxRepeaterClients; ++i) {
        if (repeaterClients_[i].active &&
            std::memcmp(repeaterClients_[i].pubKey, senderPub, 32) == 0) {
          cli = &repeaterClients_[i];
          break;
        }
      }
      uint8_t perms = 0xFFU;
      if (pass[0] == '\0' && cli != nullptr) {
        perms = cli->permissions;
      } else if (std::strcmp(pass, repeaterCfg_.adminPassword) == 0) {
        perms = rep::kPermAclAdmin;
      } else if (std::strcmp(pass, repeaterCfg_.guestPassword) == 0) {
        perms = rep::kPermAclGuest;
      }
      if (perms == 0xFFU) {
        Serial.println("[REPEATER] Remote login rejected (bad password)");
        return true;  // Handled (addressed to us, don't flood)
      }
      if (cli == nullptr) {
        size_t pick = 0;
        uint32_t oldest = 0xFFFFFFFFU;
        for (size_t i = 0; i < kMaxRepeaterClients; ++i) {
          if (!repeaterClients_[i].active) {
            pick = i;
            break;
          }
          if (repeaterClients_[i].lastActivitySec < oldest) {
            oldest = repeaterClients_[i].lastActivitySec;
            pick = i;
          }
        }
        cli = &repeaterClients_[pick];
        cli->active = true;
        std::memcpy(cli->pubKey, senderPub, 32);
        cli->lastTimestamp = 0;
      }
      if (senderTs <= cli->lastTimestamp) {
        return true;  // Replay guard
      }
      cli->lastTimestamp = senderTs;
      cli->lastActivitySec = nowSec;
      cli->permissions = perms;
      std::memcpy(cli->sharedSecret, sharedSecret, 32);

      replyLen = rep::encodeRepeaterLoginOkPayload(nowSec, perms == rep::kPermAclAdmin, perms,
                                                   esp_random(), replyBuf, sizeof(replyBuf));
      ++repeaterStats_.remoteLogins;
      Serial.printf("[REPEATER] Remote login OK (role=%s)\n",
                    perms == rep::kPermAclAdmin ? "ADMIN" : "GUEST");
    } else if (plain[4] == rep::kAnonReqTypeOwner) {
      rep::writeLe32(replyBuf, senderTs);
      rep::writeLe32(replyBuf + 4, nowSec);
      const int n = snprintf(reinterpret_cast<char*>(replyBuf + 8), sizeof(replyBuf) - 8,
                             "%s\nOff Grid OS Repeater", bsp_->settings().nodeName);
      replyLen = (n > 0) ? (8U + static_cast<size_t>(n)) : 8U;
    } else if (plain[4] == rep::kAnonReqTypeBasic) {
      rep::writeLe32(replyBuf, senderTs);
      rep::writeLe32(replyBuf + 4, nowSec);
      replyBuf[8] = 0x00;
      replyLen = 9U;
    }

    if (replyLen > 0) {
      uint8_t wire[220]{};
      const size_t wLen = rep::encodeRepeaterDatagram(
          core::meshcore::PayloadType::Response, senderPub[0], id_.ed25519Pub[0], sharedSecret,
          replyBuf, replyLen, wire, sizeof(wire));
      if (wLen > 0) {
        enqueueRepeaterTx(wire, wLen, true, 300U);
      }
    }
    ++revision_;
    return true;
  }

  // 2. PAYLOAD_TYPE_REQ (0x00): Remote Status / Telemetry / Neighbors / Owner / ACL
  if (fv.payloadType == core::meshcore::PayloadType::Req && fv.payload[0] == id_.ed25519Pub[0]) {
    const uint8_t srcHash = fv.payload[1];
    RepeaterClient* cli = nullptr;
    uint8_t plain[160]{};
    size_t ptLen = 0;
    for (size_t i = 0; i < kMaxRepeaterClients; ++i) {
      if (!repeaterClients_[i].active || repeaterClients_[i].pubKey[0] != srcHash) continue;
      ptLen = rep::decryptMeshCorePeerPayload(fv.payload, fv.payloadLen,
                                              repeaterClients_[i].sharedSecret, plain,
                                              sizeof(plain));
      if (ptLen >= 5U) {
        cli = &repeaterClients_[i];
        break;
      }
    }
    if (cli == nullptr) return false;
    cli->lastActivitySec = nowSec;

    const uint32_t senderTs = static_cast<uint32_t>(plain[0]) |
                              (static_cast<uint32_t>(plain[1]) << 8) |
                              (static_cast<uint32_t>(plain[2]) << 16) |
                              (static_cast<uint32_t>(plain[3]) << 24);
    const uint8_t reqType = plain[4];
    uint8_t replyBuf[160]{};
    size_t replyLen = 0;

    if (reqType == rep::kReqTypeGetStatus) {
      const auto bat = bsp_->power().readBattery();
      const auto& rm = radio_->metrics();
      uint16_t qCount = 0;
      for (size_t i = 0; i < kRelayQueueCap; ++i) {
        if (relayQueue_[i].active) ++qCount;
      }
      rep::WireRepeaterStatus wst{};
      wst.battMilliVolts = bat.millivolts > 0 ? static_cast<uint16_t>(bat.millivolts) : 3950U;
      wst.txQueueLen = qCount;
      wst.noiseFloorDbm =
          static_cast<int16_t>(rm.instantRssiDbm < -10.0f ? rm.instantRssiDbm : -120.0f);
      wst.lastRssiDbm = static_cast<int16_t>(rm.lastRssiDbm < 0.0f ? rm.lastRssiDbm : -120.0f);
      wst.packetsRecv = rm.rxCount;
      wst.packetsSent = rm.txCount;
      wst.totalAirTimeSec = repeaterStats_.totalTxAirtimeMs / 1000UL;
      wst.totalUpTimeSec = millis() / 1000UL;
      wst.sentFlood = repeaterStats_.relayedFlood + repeaterStats_.advertsSent;
      wst.sentDirect = repeaterStats_.relayedDirect;
      wst.recvFlood = rm.rxCount;
      wst.recvDirect = 0;
      wst.errEvents = 0;
      wst.lastSnrQ4 = static_cast<int16_t>(rm.lastSnrDb * 4.0f);
      wst.directDups = 0;
      wst.floodDups = static_cast<uint16_t>(
          repeaterStats_.droppedDup > 65535UL ? 65535U : repeaterStats_.droppedDup);
      wst.totalRxAirTimeSec = millis() / 1000UL;
      wst.recvErrors = rm.crcErrCount;
      replyLen = rep::encodeRepeaterStatusPayload(senderTs, wst, replyBuf, sizeof(replyBuf));
    } else if (reqType == rep::kReqTypeGetTelemetryData) {
      const auto bat = bsp_->power().readBattery();
      const uint16_t mv = bat.millivolts > 0 ? static_cast<uint16_t>(bat.millivolts) : 3950U;
      replyLen = rep::encodeRepeaterTelemetryPayload(senderTs, mv, replyBuf, sizeof(replyBuf));
    } else if (reqType == rep::kReqTypeGetOwnerInfo) {
      rep::writeLe32(replyBuf, senderTs);
      const int n = snprintf(reinterpret_cast<char*>(replyBuf + 4), sizeof(replyBuf) - 4,
                             "%s\n%s\nOff Grid OS Repeater", "v1.19.0", bsp_->settings().nodeName);
      replyLen = (n > 0) ? (4U + static_cast<size_t>(n)) : 4U;
    } else if (reqType == rep::kReqTypeGetAccessList && cli->permissions == rep::kPermAclAdmin) {
      rep::writeLe32(replyBuf, senderTs);
      size_t ofs = 4;
      for (size_t i = 0; i < kMaxRepeaterClients && ofs + 7 <= sizeof(replyBuf) - 4; ++i) {
        if (!repeaterClients_[i].active) continue;
        std::memcpy(replyBuf + ofs, repeaterClients_[i].pubKey, 6);
        ofs += 6;
        replyBuf[ofs++] = repeaterClients_[i].permissions;
      }
      replyLen = ofs;
    } else if (reqType == rep::kReqTypeGetNeighbours && ptLen >= 12U && plain[5] == 0U) {
      const uint8_t reqCount = plain[6];
      const uint16_t reqOffset =
          static_cast<uint16_t>(plain[7]) | (static_cast<uint16_t>(plain[8]) << 8);
      uint8_t prefixLen = plain[10];
      if (prefixLen == 0U || prefixLen > 32U) prefixLen = 4U;

      uint16_t totalNb = static_cast<uint16_t>(repeaterNeighborCount());
      uint16_t sentNb = 0;
      uint8_t listBuf[128]{};
      size_t listOfs = 0;
      uint16_t idxSeen = 0;
      for (size_t i = 0; i < kMaxRepeaterNeighbors && sentNb < reqCount; ++i) {
        if (!repeaterNeighbors_[i].active) continue;
        if (idxSeen++ < reqOffset) continue;
        const size_t entrySz = static_cast<size_t>(prefixLen) + 5U;
        if (listOfs + entrySz > sizeof(listBuf)) break;
        std::memcpy(listBuf + listOfs, repeaterNeighbors_[i].pubKey, prefixLen);
        listOfs += prefixLen;
        const uint32_t age =
            (nowSec >= repeaterNeighbors_[i].heardSec) ? (nowSec - repeaterNeighbors_[i].heardSec) : 0U;
        rep::writeLe32(listBuf + listOfs, age);
        listOfs += 4;
        listBuf[listOfs++] = static_cast<uint8_t>(repeaterNeighbors_[i].snrQ4);
        ++sentNb;
      }
      rep::writeLe32(replyBuf, senderTs);
      rep::writeLe16(replyBuf + 4, totalNb);
      rep::writeLe16(replyBuf + 6, sentNb);
      if (listOfs > 0) std::memcpy(replyBuf + 8, listBuf, listOfs);
      replyLen = 8U + listOfs;
    }

    if (replyLen > 0) {
      uint8_t wire[220]{};
      const size_t wLen = rep::encodeRepeaterDatagram(
          core::meshcore::PayloadType::Response, cli->pubKey[0], id_.ed25519Pub[0],
          cli->sharedSecret, replyBuf, replyLen, wire, sizeof(wire));
      if (wLen > 0) {
        enqueueRepeaterTx(wire, wLen, true, 300U);
      }
      ++repeaterStats_.remoteRequests;
      ++revision_;
    }
    return true;
  }

  // 3. PAYLOAD_TYPE_TXT_MSG with TXT_TYPE_CLI_DATA / TXT_TYPE_CLI_COMMAND from Admin ACL client
  if (fv.payloadType == core::meshcore::PayloadType::TxtMsg && fv.payload[0] == id_.ed25519Pub[0]) {
    const uint8_t srcHash = fv.payload[1];
    RepeaterClient* cli = nullptr;
    uint8_t plain[192]{};
    size_t ptLen = 0;
    for (size_t i = 0; i < kMaxRepeaterClients; ++i) {
      if (!repeaterClients_[i].active || repeaterClients_[i].pubKey[0] != srcHash) continue;
      ptLen = rep::decryptMeshCorePeerPayload(fv.payload, fv.payloadLen,
                                              repeaterClients_[i].sharedSecret, plain,
                                              sizeof(plain));
      if (ptLen >= 6U) {
        cli = &repeaterClients_[i];
        break;
      }
    }
    if (cli == nullptr) return false;
    const uint8_t txtType = (plain[4] >> 2) & 0x3FU;
    if (txtType != rep::kTxtTypeCliData && txtType != rep::kTxtTypeCliCommand) {
      return false;  // Normal chat DM -> let standard MeshService DM handler process it
    }
    if (cli->permissions != rep::kPermAclAdmin) {
      return true;  // Non-admin CLI ignored
    }
    cli->lastActivitySec = nowSec;
    plain[ptLen < sizeof(plain) ? ptLen : sizeof(plain) - 1U] = '\0';
    const char* cmd = reinterpret_cast<const char*>(plain + 5);
    char replyText[150]{};
    if (std::strcmp(cmd, "ver") == 0) {
      snprintf(replyText, sizeof(replyText), "v1.19.0 (Off Grid OS Repeater)");
    } else if (std::strcmp(cmd, "clock") == 0) {
      snprintf(replyText, sizeof(replyText), "%lu", static_cast<unsigned long>(nowSec));
    } else if (std::strncmp(cmd, "time ", 5) == 0) {
      const unsigned long reqEpoch = std::strtoul(cmd + 5, nullptr, 10);
      if (reqEpoch >= 1700000000UL) {
        struct timeval tv{};
        tv.tv_sec = static_cast<time_t>(reqEpoch);
        tv.tv_usec = 0;
        settimeofday(&tv, nullptr);
        snprintf(replyText, sizeof(replyText), "OK - time %lu", reqEpoch);
      } else {
        snprintf(replyText, sizeof(replyText), "ERR - invalid epoch");
      }
    } else if (std::strcmp(cmd, "get name") == 0) {
      snprintf(replyText, sizeof(replyText), "-> %s", bsp_->settings().nodeName);
    } else if (std::strcmp(cmd, "get freq") == 0) {
      const auto& rc = radio_->config();
      snprintf(replyText, sizeof(replyText), "-> %lu.%03lu SF%u BW%lu CR%u",
               static_cast<unsigned long>(rc.freqKhz / 1000U),
               static_cast<unsigned long>(rc.freqKhz % 1000U), static_cast<unsigned>(rc.sf),
               static_cast<unsigned long>(rc.bwHz / 1000U), static_cast<unsigned>(rc.crDenom));
    } else if (std::strcmp(cmd, "get tx") == 0) {
      snprintf(replyText, sizeof(replyText), "-> %d dBm", static_cast<int>(radio_->config().txPowerDbm));
    } else if (std::strcmp(cmd, "get repeat") == 0) {
      snprintf(replyText, sizeof(replyText), "-> %s", repeaterCfg_.enabled ? "on" : "off");
    } else if (std::strcmp(cmd, "set repeat off") == 0) {
      auto nc = repeaterCfg_;
      nc.enabled = false;
      setRepeaterConfig(nc, true);
      snprintf(replyText, sizeof(replyText), "OK - repeat off");
    } else if (std::strcmp(cmd, "advert") == 0) {
      sendAnnounce(false);
      snprintf(replyText, sizeof(replyText), "OK - Flood advert sent");
    } else if (std::strcmp(cmd, "neighbors") == 0) {
      snprintf(replyText, sizeof(replyText), "%u direct neighbors",
               static_cast<unsigned>(repeaterNeighborCount()));
    } else if (std::strcmp(cmd, "stats-core") == 0) {
      const auto bat = bsp_->power().readBattery();
      snprintf(replyText, sizeof(replyText), "bat=%umV up=%lus duty=%u%%",
               static_cast<unsigned>(bat.millivolts), static_cast<unsigned long>(millis() / 1000UL),
               static_cast<unsigned>(repeaterStats_.dutyPct));
    } else if (std::strcmp(cmd, "stats-packets") == 0) {
      snprintf(replyText, sizeof(replyText), "rx=%lu flood=%lu direct=%lu dup=%lu loop=%lu",
               static_cast<unsigned long>(radio_->metrics().rxCount),
               static_cast<unsigned long>(repeaterStats_.relayedFlood),
               static_cast<unsigned long>(repeaterStats_.relayedDirect),
               static_cast<unsigned long>(repeaterStats_.droppedDup),
               static_cast<unsigned long>(repeaterStats_.droppedLoop));
    } else if (std::strcmp(cmd, "reboot") == 0) {
      snprintf(replyText, sizeof(replyText), "Rebooting...");
      pendingRepeaterRebootAtMs_ = millis() + 1400U;
    } else {
      snprintf(replyText, sizeof(replyText), "Unknown cmd: %.40s", cmd);
    }

    uint8_t wire[220]{};
    const size_t wLen = rep::encodeRepeaterCliReplyPacket(
        cli->pubKey[0], id_.ed25519Pub[0], cli->sharedSecret, nowSec, replyText, wire, sizeof(wire));
    if (wLen > 0) {
      enqueueRepeaterTx(wire, wLen, true, 500U);
    }
    ++repeaterStats_.remoteRequests;
    ++revision_;
    return true;
  }

  return false;
}

void MeshService::considerRepeaterRelay(const radio::RadioPacket& pkt) {
  if (radio_ == nullptr || radio_->metrics().listenOnly) return;
  if (pkt.crcError || pkt.len < 3) return;

  const auto proto = activeProtocol();
  const bool allowMc = repeaterCfg_.enabled && repeaterCfg_.relayMeshCore;
  const bool allowMt =
      (repeaterCfg_.enabled && repeaterCfg_.relayMeshtastic) || mtClientRebroadcast_;
  if (proto == core::MeshProtocol::MeshCore && !allowMc) return;
  if (proto == core::MeshProtocol::Meshtastic && !allowMt) return;

  // Handle remote repeater server requests addressed to THIS node first (don't flood-relay them!)
  if (proto == core::MeshProtocol::MeshCore && handleRepeaterServerRx(pkt)) {
    return;
  }

  uint8_t relayWire[255]{};
  size_t relayLen = 0;
  uint64_t dedupKey = 0;
  core::repeater::RelayDecision dec = core::repeater::RelayDecision::Ignore;
  bool isDiscoverResp = false;

  // MeshCore zero-hop Node Discovery (CONTROL 0x80 DISCOVER_REQ) -> rate-limited Repeater reply
  if (proto == core::MeshProtocol::MeshCore) {
    core::meshcore::FrameView fv{};
    if (core::meshcore::parseFrame(pkt.data, pkt.len, fv) &&
        fv.routeType == core::meshcore::RouteType::Direct &&
        fv.payloadType == core::meshcore::PayloadType::Control && fv.hopCount == 0U &&
        fv.payloadLen >= 6U && (fv.payload[0] & 0xF0U) == 0x80U) {
      const uint32_t nowMs = millis();
      const uint8_t typeFilter = fv.payload[1];
      if ((lastDiscoverRespMs_ == 0U || (nowMs - lastDiscoverRespMs_) >= 15000U) &&
          (typeFilter & (1U << static_cast<uint8_t>(core::meshcore::NodeRole::Repeater))) != 0U) {
        const bool prefixOnly = (fv.payload[0] & 0x01U) != 0U;
        const size_t keyBytes = prefixOnly ? 8U : 32U;
        int32_t snrQ = static_cast<int32_t>(pkt.snrDb * 4.0f);
        if (snrQ < -128) snrQ = -128;
        if (snrQ > 127) snrQ = 127;
        relayWire[0] = static_cast<uint8_t>(
            (static_cast<uint8_t>(core::meshcore::PayloadType::Control) << 2) |
            static_cast<uint8_t>(core::meshcore::RouteType::Direct));
        relayWire[1] = 0x00;
        relayWire[2] =
            static_cast<uint8_t>(0x90U | static_cast<uint8_t>(core::meshcore::NodeRole::Repeater));
        relayWire[3] = static_cast<uint8_t>(static_cast<int8_t>(snrQ));
        std::memcpy(relayWire + 4, fv.payload + 2, 4);
        std::memcpy(relayWire + 8, id_.ed25519Pub, keyBytes);
        relayLen = 8U + keyBytes;
        dedupKey = core::repeater::fnv1a64Update(core::repeater::fnv1a64Init(), fv.payload, 6);
        lastDiscoverRespMs_ = (nowMs == 0U) ? 1U : nowMs;
        isDiscoverResp = true;
        dec = core::repeater::RelayDecision::RelayDirect;
      }
    }
  }

  if (dec == core::repeater::RelayDecision::Ignore) {
    if (proto == core::MeshProtocol::MeshCore) {
      dec = core::repeater::prepareMeshCoreRelay(pkt.data, pkt.len, id_.ed25519Pub, pkt.snrDb,
                                                 repeaterCfg_.maxFloodHops, relayWire,
                                                 sizeof(relayWire), relayLen, dedupKey,
                                                 repeaterCfg_.loopDetect);
    } else {
      dec = core::repeater::prepareMeshtasticRelay(pkt.data, pkt.len, id_.meshtasticNodeId,
                                                   relayWire, sizeof(relayWire), relayLen,
                                                   dedupKey);
    }
  }

  if (dec == core::repeater::RelayDecision::Ignore) return;
  ++repeaterStats_.rxConsidered;

  if (dec == core::repeater::RelayDecision::MaxHops) {
    ++repeaterStats_.droppedMaxHops;
    ++revision_;
    return;
  }
  if (dec == core::repeater::RelayDecision::Looped) {
    ++repeaterStats_.droppedLoop;
    ++revision_;
    return;
  }

  if (relayDedup_.checkAndInsert(dedupKey)) {
    ++repeaterStats_.droppedDup;
    if (dec == core::repeater::RelayDecision::RelayFlood) {
      for (size_t i = 0; i < kRelayQueueCap; ++i) {
        if (relayQueue_[i].active && !relayQueue_[i].isDirect &&
            relayQueue_[i].dedupKey == dedupKey) {
          relayQueue_[i].active = false;
        }
      }
    }
    ++revision_;
    return;
  }

  const auto& rc = radio_->config();
  const auto budget = core::computeLinkBudget(rc.bwHz, rc.sf, rc.crDenom, rc.txPowerDbm,
                                              rc.preambleLen, relayLen, rc.crcEnabled);
  const uint32_t estAirMs =
      budget.airtimeMs > 10.0f ? static_cast<uint32_t>(budget.airtimeMs + 1.0f) : 25U;
  const bool isDirect = (dec == core::repeater::RelayDecision::RelayDirect);
  const uint8_t rnd = static_cast<uint8_t>(esp_random() & 0xFFU);
  // Widened random backoff on DISCOVER_RESP (250..1200ms) so multiple nearby repeaters don't collide
  const uint32_t backoffMs =
      isDiscoverResp ? (250U + (static_cast<uint32_t>(rnd) * 4U))
                     : core::repeater::computeRelayBackoffMs(pkt.snrDb, estAirMs, isDirect, rnd);
  if (enqueueRepeaterTx(relayWire, relayLen, isDirect, backoffMs)) {
    for (size_t i = 0; i < kRelayQueueCap; ++i) {
      if (relayQueue_[i].active && relayQueue_[i].dedupKey == 0 &&
          relayQueue_[i].wireLen == relayLen) {
        relayQueue_[i].dedupKey = dedupKey;
        break;
      }
    }
  }
}

void MeshService::tickRepeater(uint32_t nowMs) {
  if (pendingRepeaterRebootAtMs_ != 0U &&
      static_cast<int32_t>(nowMs - pendingRepeaterRebootAtMs_) >= 0) {
    pendingRepeaterRebootAtMs_ = 0U;
    ESP.restart();
  }
  if ((!repeaterCfg_.enabled && !mtClientRebroadcast_) || radio_ == nullptr) return;

  if ((nowMs - lastRepeaterDutySyncMs_) >= 2000U) {
    lastRepeaterDutySyncMs_ = nowMs;
    repeaterStats_.airtimeMs60s = dutyTracker_.windowAirtimeMs(nowMs);
    repeaterStats_.dutyPct = dutyTracker_.dutyPct(nowMs);
  }

  if (radio_->metrics().transmitting || radio_->metrics().listenOnly) return;

  size_t pick = kRelayQueueCap;
  for (size_t i = 0; i < kRelayQueueCap; ++i) {
    const auto& q = relayQueue_[i];
    if (!q.active) continue;
    if (static_cast<int32_t>(nowMs - q.sendAtMs) < 0) continue;
    if (pick == kRelayQueueCap || (q.isDirect && !relayQueue_[pick].isDirect) ||
        (q.isDirect == relayQueue_[pick].isDirect &&
         static_cast<int32_t>(q.sendAtMs - relayQueue_[pick].sendAtMs) < 0)) {
      pick = i;
    }
  }

  if (pick < kRelayQueueCap) {
    auto& q = relayQueue_[pick];
    q.active = false;
    if (!dutyTracker_.canTransmit(nowMs, q.estAirtimeMs, repeaterCfg_.maxDutyCyclePct)) {
      ++repeaterStats_.droppedDuty;
      ++revision_;
      return;
    }
    const auto err = radio_->transmit(q.wire, q.wireLen);
    if (err == core::Error::Ok) {
      dutyTracker_.recordTx(nowMs, q.estAirtimeMs);
      repeaterStats_.totalTxAirtimeMs += q.estAirtimeMs;
      repeaterStats_.airtimeMs60s = dutyTracker_.windowAirtimeMs(nowMs);
      repeaterStats_.dutyPct = dutyTracker_.dutyPct(nowMs);
      if (q.isDirect) {
        ++repeaterStats_.relayedDirect;
      } else {
        ++repeaterStats_.relayedFlood;
      }
      Serial.printf("[%s TX] %s len=%u air=%lums duty=%u%%\n",
                    repeaterCfg_.enabled ? "REPEATER" : "MT CLIENT",
                    q.isDirect ? "DIRECT" : "FLOOD", static_cast<unsigned>(q.wireLen),
                    static_cast<unsigned long>(q.estAirtimeMs),
                    static_cast<unsigned>(repeaterStats_.dutyPct));
      ++revision_;
      return;
    }
  }

  if (!repeaterCfg_.enabled) return;

  // Dual advert schedule: polite Zero-Hop local advert + periodic Flood advert
  if (repeaterCfg_.localAdvertIntervalMin > 0U && nextLocalAdvertMs_ != 0U &&
      static_cast<int32_t>(nowMs - nextLocalAdvertMs_) >= 0) {
    nextLocalAdvertMs_ =
        nowMs + static_cast<uint32_t>(repeaterCfg_.localAdvertIntervalMin) * 60000UL;
    if (sendAnnounce(true) == core::Error::Ok) {
      Serial.println("[REPEATER] Sent periodic Zero-Hop Local Advert");
    }
    return;
  }

  if (repeaterCfg_.advertIntervalMin > 0U && nextRepeaterAdvertMs_ != 0U &&
      static_cast<int32_t>(nowMs - nextRepeaterAdvertMs_) >= 0) {
    nextRepeaterAdvertMs_ =
        nowMs + static_cast<uint32_t>(repeaterCfg_.advertIntervalMin) * 60000UL;
    if (sendAnnounce(false) == core::Error::Ok) {
      Serial.println("[REPEATER] Sent periodic Flood Repeater Advert");
    }
  }
}

void MeshService::handleRxPacket(const radio::RadioPacket& pkt) {
  if (!initialized_ || pkt.crcError || pkt.len == 0) return;
  if (activeProtocol() == core::MeshProtocol::Reticulum) {
    handleReticulumRx(pkt);
    return;
  }
  syncDefaultMeshtasticChannel();
  if (repeaterCfg_.enabled ||
      (activeProtocol() == core::MeshProtocol::Meshtastic && mtClientRebroadcast_)) {
    considerRepeaterRelay(pkt);
  }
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

  if (fv.payloadType == core::meshcore::PayloadType::Trace) {
    uint32_t tag = 0;
    uint32_t auth = 0;
    uint8_t hashes[8]{};
    size_t hashCount = 0;
    int8_t snrQ4[8]{};
    size_t snrCount = 0;
    if (core::meshcore::decodeTracePacket(pkt.data, pkt.len, tag, auth, hashes, hashCount, snrQ4,
                                          snrCount) &&
        activeTrace_.status == TraceStatus::Pending &&
        activeTrace_.protocol == core::MeshProtocol::MeshCore && tag == activeTrace_.traceTag &&
        snrCount >= 1U) {
      activeTrace_.status = TraceStatus::Done;
      activeTrace_.rttMs = millis() - activeTrace_.startedMs;
      activeTrace_.rxSnrDb = pkt.snrDb;
      activeTrace_.rxRssiDbm = pkt.rssiDbm;
      activeTrace_.hopsTowardsCount = 0;
      activeTrace_.snrTowardsCount = 0;
      activeTrace_.hopsBackCount = 0;
      activeTrace_.snrBackCount = 0;
      for (size_t i = 0; i < snrCount && i < 8U; ++i) {
        activeTrace_.snrTowards[activeTrace_.snrTowardsCount++] = snrQ4[i];
        if (i + 1U < snrCount && i < hashCount) {
          activeTrace_.hopsTowards[activeTrace_.hopsTowardsCount++] = hashes[i];
        }
      }
      int32_t backQ = static_cast<int32_t>(pkt.snrDb * 4.0f);
      if (backQ < -128) backQ = -128;
      if (backQ > 127) backQ = 127;
      activeTrace_.snrBack[0] = static_cast<int8_t>(backQ);
      activeTrace_.snrBackCount = 1;
      ++revision_;
      Serial.printf("[MC TRACE] Reply tag=0x%08lx rtt=%lums targetSnr=%.1f backSnr=%.1f\n",
                    static_cast<unsigned long>(tag), static_cast<unsigned long>(activeTrace_.rttMs),
                    static_cast<double>(snrQ4[0]) / 4.0, static_cast<double>(pkt.snrDb));
    }
    return;
  }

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
    const uint32_t nowSec = currentEpochSec();
    peer->lastHeardSec = (nowSec >= 1700000000U)
                             ? nowSec
                             : (mcDecScratch_.timestampSec >= 1700000000U
                                    ? mcDecScratch_.timestampSec
                                    : nowSec);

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
    if (fv.hopCount == 0U) {
      recordRepeaterNeighbor(mcDecScratch_.advertPubKey, mcDecScratch_.timestampSec, pkt.snrDb);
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
    MessageRoute mcRoute{};
    if (fv.path != nullptr && fv.hopCount > 0U && fv.pathHashSize > 0U) {
      const size_t cnt = (fv.hopCount < 8U) ? fv.hopCount : 8U;
      for (size_t i = 0; i < cnt; ++i) {
        const size_t off = i * fv.pathHashSize;
        if (off >= fv.pathByteLen) break;
        mcRoute.hopHashes[mcRoute.hopHashCount++] = fv.path[off];
      }
    }

    // Detect a MeshCore repeater echoing our own recent outgoing channel broadcast
    // back over RF: upgrade the original outgoing message to delivered=true with
    // repeater hop/route metadata instead of appending a duplicate incoming bubble.
    const uint32_t nowSec = currentEpochSec();
    const uint32_t rxTs = (nowSec >= 1700000000U)
                              ? nowSec
                              : (mcDecScratch_.timestampSec >= 1700000000U
                                     ? mcDecScratch_.timestampSec
                                     : nowSec);
    const size_t start = (msgHead_ + kMaxMessages - msgCount_) % kMaxMessages;
    for (size_t rev = 0; rev < msgCount_; ++rev) {
      const size_t idx = (start + msgCount_ - 1U - rev) % kMaxMessages;
      auto& existing = messages_[idx];
      if (!existing.outgoing || !existing.isChannel ||
          existing.protocol != core::MeshProtocol::MeshCore ||
          existing.channelId != mcDecScratch_.matchedChannelId) {
        continue;
      }
      const bool pktMatch =
          (existing.packetId != 0U && existing.packetId == mcDecScratch_.timestampSec);
      const uint32_t dt = (rxTs >= existing.timestampSec)
                              ? (rxTs - existing.timestampSec)
                              : (existing.timestampSec - rxTs);
      const bool sameSenderAndText =
          (std::strcmp(existing.senderName, mcDecScratch_.senderName) == 0) &&
          (std::strcmp(existing.text, mcDecScratch_.text) == 0);
      if (sameSenderAndText && (pktMatch || dt <= 180U)) {
        existing.delivered = true;
        if (fv.hopCount > 0U && (existing.hops == 0U || fv.hopCount < existing.hops)) {
          existing.hops = fv.hopCount;
          existing.rssiDbm = pkt.rssiDbm;
          existing.snrDb = pkt.snrDb;
          msgRoutes_[idx] = mcRoute;
        }
        dirtyMessages_ = true;
        ++revision_;
        Serial.printf("[MC GRP ECHO] Repeater confirmed seq=%lu hops=%u rssi=%.0f\n",
                      static_cast<unsigned long>(existing.seqId),
                      static_cast<unsigned>(fv.hopCount), static_cast<double>(pkt.rssiDbm));
        return;
      }
    }

    core::MeshMessage msg{};
    msg.protocol = core::MeshProtocol::MeshCore;
    msg.isChannel = true;
    msg.channelId = mcDecScratch_.matchedChannelId;
    msg.packetId = mcDecScratch_.timestampSec;
    msg.timestampSec = rxTs;
    msg.rssiDbm = pkt.rssiDbm;
    msg.snrDb = pkt.snrDb;
    msg.hops = fv.hopCount;
    msg.outgoing = false;
    copyStr(msg.senderName, mcDecScratch_.senderName);
    copyStr(msg.text, mcDecScratch_.text);
    appendMessage(msg, &mcRoute);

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
    const uint32_t nowSec = currentEpochSec();
    const uint32_t rxTs = (nowSec >= 1700000000U)
                              ? nowSec
                              : (mcDecScratch_.timestampSec >= 1700000000U
                                     ? mcDecScratch_.timestampSec
                                     : nowSec);
    peer->lastHeardSec = rxTs;
    ++peer->unread;
    copyStr(peer->lastPreview, mcDecScratch_.text);
    dirtyPeers_ = true;

    core::MeshMessage msg{};
    msg.protocol = core::MeshProtocol::MeshCore;
    msg.isChannel = false;
    msg.peerNodeId = mcDecScratch_.senderNodeId;
    msg.packetId = mcDecScratch_.expectedAckHash;
    msg.timestampSec = rxTs;
    msg.rssiDbm = pkt.rssiDbm;
    msg.snrDb = pkt.snrDb;
    msg.hops = fv.hopCount;
    msg.outgoing = false;
    msg.pkiEncrypted = true;
    copyStr(msg.senderName, peer->longName);
    copyStr(msg.text, mcDecScratch_.text);
    MessageRoute mcRoute{};
    if (fv.path != nullptr && fv.hopCount > 0U && fv.pathHashSize > 0U) {
      const size_t cnt = (fv.hopCount < 8U) ? fv.hopCount : 8U;
      for (size_t i = 0; i < cnt; ++i) {
        const size_t off = i * fv.pathHashSize;
        if (off >= fv.pathByteLen) break;
        mcRoute.hopHashes[mcRoute.hopHashCount++] = fv.path[off];
      }
    }
    appendMessage(msg, &mcRoute);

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
    // Official Meshtastic records heard RF senders from the cleartext 16B header even when
    // payload uses a private/unjoined channel, so nearby nodes still show up in NodeDB.
    if (hdr.from != 0U && hdr.from != core::meshtastic::kBroadcastAddr &&
        !isDuplicate(hdr.from, hdr.id)) {
      const uint8_t rawHops =
          (hdr.hopStart >= hdr.hopLimit) ? static_cast<uint8_t>(hdr.hopStart - hdr.hopLimit) : 0U;
      core::MeshPeer* rawPeer = upsertPeer(core::MeshProtocol::Meshtastic, hdr.from, true);
      if (rawPeer != nullptr) {
        rawPeer->lastRssiDbm = pkt.rssiDbm;
        rawPeer->lastSnrDb = pkt.snrDb;
        rawPeer->lastHops = rawHops;
        rawPeer->lastHeardSec = currentEpochSec();
        dirtyPeers_ = true;
        ++revision_;
        if (peerUpdatedCb_ != nullptr) {
          peerUpdatedCb_(*rawPeer, peerUpdatedCtx_);
        }
      }
    }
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
      core::sanitizeUtf8Copy(meshDecScratch_.longName, peer->longName, sizeof(peer->longName));
    }
    if (meshDecScratch_.shortName[0] != '\0') {
      core::sanitizeUtf8Copy(meshDecScratch_.shortName, peer->shortName, sizeof(peer->shortName));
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

  if (meshDecScratch_.port == core::meshtastic::PortNum::Traceroute) {
    int32_t rxQ = static_cast<int32_t>(pkt.snrDb * 4.0f);
    if (rxQ < -128) rxQ = -128;
    if (rxQ > 127) rxQ = 127;
    const int8_t rxSnrQ4 = static_cast<int8_t>(rxQ);

    if (meshDecScratch_.header.to == id_.meshtasticNodeId && meshDecScratch_.wantResponse &&
        !radio_->metrics().listenOnly) {
      pendingTraceReply_ = PendingTraceReply{};
      pendingTraceReply_.active = true;
      pendingTraceReply_.sendAtMs = millis() + 350U;
      pendingTraceReply_.toNode = meshDecScratch_.header.from;
      pendingTraceReply_.requestId = meshDecScratch_.header.id;
      pendingTraceReply_.channelId = meshDecScratch_.matchedChannelId;
      pendingTraceReply_.routeTowardsCount = meshDecScratch_.routeTowardsCount;
      for (uint8_t i = 0; i < meshDecScratch_.routeTowardsCount && i < 8U; ++i) {
        pendingTraceReply_.routeTowards[i] = meshDecScratch_.routeTowards[i];
      }
      pendingTraceReply_.snrTowardsCount = meshDecScratch_.snrTowardsCount;
      for (uint8_t i = 0; i < meshDecScratch_.snrTowardsCount && i < 8U; ++i) {
        pendingTraceReply_.snrTowards[i] = meshDecScratch_.snrTowards[i];
      }
      if (pendingTraceReply_.snrTowardsCount < 8U) {
        pendingTraceReply_.snrTowards[pendingTraceReply_.snrTowardsCount++] = rxSnrQ4;
      }
      Serial.printf("[MESH TRACE] Req from=!%08lx hops=%u -> queuing reply\n",
                    static_cast<unsigned long>(meshDecScratch_.header.from),
                    static_cast<unsigned>(meshDecScratch_.routeTowardsCount));
    } else if (meshDecScratch_.header.to == id_.meshtasticNodeId &&
               activeTrace_.status == TraceStatus::Pending &&
               activeTrace_.protocol == core::MeshProtocol::Meshtastic &&
               (meshDecScratch_.requestId == activeTrace_.requestId ||
                (!meshDecScratch_.wantResponse &&
                 meshDecScratch_.header.from == activeTrace_.targetNodeId))) {
      activeTrace_.status = TraceStatus::Done;
      activeTrace_.rttMs = millis() - activeTrace_.startedMs;
      activeTrace_.rxSnrDb = pkt.snrDb;
      activeTrace_.rxRssiDbm = pkt.rssiDbm;
      activeTrace_.hopsTowardsCount = meshDecScratch_.routeTowardsCount;
      for (uint8_t i = 0; i < meshDecScratch_.routeTowardsCount && i < 8U; ++i) {
        activeTrace_.hopsTowards[i] = meshDecScratch_.routeTowards[i];
      }
      activeTrace_.snrTowardsCount = meshDecScratch_.snrTowardsCount;
      for (uint8_t i = 0; i < meshDecScratch_.snrTowardsCount && i < 8U; ++i) {
        activeTrace_.snrTowards[i] = meshDecScratch_.snrTowards[i];
      }
      activeTrace_.hopsBackCount = meshDecScratch_.routeBackCount;
      for (uint8_t i = 0; i < meshDecScratch_.routeBackCount && i < 8U; ++i) {
        activeTrace_.hopsBack[i] = meshDecScratch_.routeBack[i];
      }
      activeTrace_.snrBackCount = meshDecScratch_.snrBackCount;
      for (uint8_t i = 0; i < meshDecScratch_.snrBackCount && i < 8U; ++i) {
        activeTrace_.snrBack[i] = meshDecScratch_.snrBack[i];
      }
      if (activeTrace_.snrBackCount < 8U &&
          activeTrace_.snrBackCount <= activeTrace_.hopsBackCount) {
        activeTrace_.snrBack[activeTrace_.snrBackCount++] = rxSnrQ4;
      }
      ++revision_;
      Serial.printf("[MESH TRACE] Reply from=!%08lx rtt=%lums fwdHops=%u backHops=%u snr=%.1f\n",
                    static_cast<unsigned long>(meshDecScratch_.header.from),
                    static_cast<unsigned long>(activeTrace_.rttMs),
                    static_cast<unsigned>(activeTrace_.hopsTowardsCount),
                    static_cast<unsigned>(activeTrace_.hopsBackCount),
                    static_cast<double>(pkt.snrDb));
    }
    dirtyPeers_ = true;
    ++revision_;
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
    MessageRoute mtRoute{};
    mtRoute.replyToPacketId = meshDecScratch_.replyId;
    if (hops > 0U && meshDecScratch_.header.relayNode != 0U) {
      mtRoute.hopHashes[0] = meshDecScratch_.header.relayNode;
      mtRoute.hopHashCount = 1U;
    }
    appendMessage(msg, &mtRoute);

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

  // Telemetry / MapReport / NeighborInfo / Traceroute etc.: persist & notify companion app too!
  dirtyPeers_ = true;
  ++revision_;
  if (peerUpdatedCb_ != nullptr) {
    peerUpdatedCb_(*peer, peerUpdatedCtx_);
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
      core::sanitizeUtf8Copy(meshDecScratch_.longName, peer->longName, sizeof(peer->longName));
    }
    if (meshDecScratch_.shortName[0] != '\0') {
      core::sanitizeUtf8Copy(meshDecScratch_.shortName, peer->shortName, sizeof(peer->shortName));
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
    MessageRoute mtRoute{};
    mtRoute.replyToPacketId = meshDecScratch_.replyId;
    if (hops > 0U && meshDecScratch_.header.relayNode != 0U) {
      mtRoute.hopHashes[0] = meshDecScratch_.header.relayNode;
      mtRoute.hopHashCount = 1U;
    }
    appendMessage(msg, &mtRoute);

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
                                            bool wantAck,
                                            uint32_t replyToPacketId) {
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
        sizeof(txWire_), mtBitfield, replyToPacketId);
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
  MessageRoute txRoute{};
  if (ch->protocol == core::MeshProtocol::Meshtastic) {
    txRoute.replyToPacketId = replyToPacketId;
  }
  appendMessage(msg, &txRoute);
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
                                           bool wantAck,
                                           uint32_t replyToPacketId) {
  if (!initialized_ || radio_ == nullptr) return core::Error::NotInitialized;
  if (text == nullptr || text[0] == '\0') return core::Error::InvalidArg;

  core::MeshPeer* peer = upsertPeer(activeProtocol(), peerNodeId);
  if (peer == nullptr) return core::Error::NotFound;

  if (peer->protocol == core::MeshProtocol::Reticulum) {
    const ReticulumPeerInfo* rp = findRnsPeerByNodeId(peerNodeId);
    if (rp == nullptr) return core::Error::NotFound;
    uint8_t ephPriv[32]{};
    uint8_t iv[16]{};
    esp_fill_random(ephPriv, sizeof(ephPriv));
    esp_fill_random(iv, sizeof(iv));
    const uint8_t* encPub = rp->hasRatchet ? rp->ratchetPub : rp->x25519Pub;
    const size_t rpIdx = static_cast<size_t>(rp - rnsPeers_);
    const uint8_t peerStampCost = (rpIdx < kMaxRnsPeers) ? rnsPeerStampCost_[rpIdx] : 0U;
    uint8_t pktHash[32]{};
    const size_t h1Len = core::reticulum::buildLxmfOpportunisticPacket(
        rnsId_, rp->destHash, rp->identityHash, encPub, currentEpochSec(), "", text, ephPriv, iv,
        rnsScratch_, sizeof(rnsScratch_), pktHash, peerStampCost);
    if (h1Len == 0U) return core::Error::InvalidArg;

    const uint8_t* txBuf = rnsScratch_;
    size_t txLen = h1Len;
    if (rp->hasTransportNextHop) {
      const size_t h2Len = core::reticulum::wrapHeader1ToHeader2(
          rnsScratch_, h1Len, rp->transportNextHop, 0U, rnsH2Scratch_, sizeof(rnsH2Scratch_));
      if (h2Len == 0U) return core::Error::InvalidArg;
      txBuf = rnsH2Scratch_;
      txLen = h2Len;
    }

    if (!rp->viaTcp) {
      if (radio_->metrics().listenOnly || !radio_->metrics().enabled) {
        return core::Error::Blocked;
      }
      if (rnsTxCount_ >= kRnsTxQueueCap) {
        return core::Error::OutOfMemory;
      }
    } else {
      if (rnsTcpTxCb_ == nullptr || !rnsTcpTxCb_(txBuf, txLen, rnsTcpTxCtx_)) {
        return core::Error::NotInitialized;
      }
    }

    const auto& rc = radio_->config();
    const auto est = core::computeLinkBudget(rc.bwHz, rc.sf, rc.crDenom, rc.txPowerDbm,
                                             rc.preambleLen, txLen, rc.crcEnabled);
    core::MeshMessage msg{};
    msg.protocol = core::MeshProtocol::Reticulum;
    msg.isChannel = false;
    msg.viaMqtt = rp->viaTcp;
    msg.peerNodeId = peerNodeId;
    msg.packetId = core::reticulum::destHashToNodeId(pktHash);
    msg.timestampSec = currentEpochSec();
    msg.airtimeMs =
        rp->viaTcp ? 0U : static_cast<uint16_t>(est.airtimeMs > 65535.0f ? 65535U : est.airtimeMs);
    msg.outgoing = true;
    msg.pkiEncrypted = true;
    copyStr(msg.senderName, bsp_->settings().nodeName);
    copyStr(msg.text, text);
    appendMessage(msg);
    const uint32_t seq = nextSeqId_ - 1U;

    if (rp->viaTcp) {
      dirtyPeers_ = true;  // Persist any TCP peer the user actually chats with
    } else {
      enqueueRnsTx(txBuf, txLen, seq);
    }
    trackRnsProof(seq, peerNodeId, pktHash);
    formatPreview(peer->lastPreview, "You: ", text);
    return core::Error::Ok;
  }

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
          wantAck, txWire_, sizeof(txWire_), mtBitfield, replyToPacketId);
      usedPki = (wireLen > 0);
    }
    if (!usedPki) {
      const core::MeshChannel* defCh = findChannelById(0);
      if (defCh == nullptr) return core::Error::NotFound;
      wireLen = core::meshtastic::encodeTextPacket(id_.meshtasticNodeId, peerNodeId, pktId, *defCh,
                                                   text, wantAck, txWire_, sizeof(txWire_),
                                                   mtBitfield, replyToPacketId);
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
  MessageRoute txRoute{};
  if (peer->protocol == core::MeshProtocol::Meshtastic) {
    txRoute.replyToPacketId = replyToPacketId;
  }
  appendMessage(msg, &txRoute);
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

core::Error MeshService::sendAnnounce(bool zeroHop) {
  if (!initialized_ || radio_ == nullptr) return core::Error::NotInitialized;
  if (activeProtocol() == core::MeshProtocol::Reticulum) {
    uint8_t rand5[5]{};
    esp_fill_random(rand5, sizeof(rand5));
    const uint8_t* stampPtr = rnsHasDestStamp_ ? rnsDestStamp_ : nullptr;
    const size_t rnsLen = core::reticulum::buildLxmfAnnounce(
        rnsId_, bsp_->settings().nodeName, rand5, currentEpochSec(), rnsScratch_,
        sizeof(rnsScratch_), false, nullptr, stampPtr);
    if (rnsLen == 0U) return core::Error::InvalidArg;
    const bool sentTcp =
        (rnsTcpTxCb_ != nullptr) ? rnsTcpTxCb_(rnsScratch_, rnsLen, rnsTcpTxCtx_) : false;
    const bool sentLora = (!radio_->metrics().listenOnly && radio_->metrics().enabled)
                              ? enqueueRnsTx(rnsScratch_, rnsLen, 0U)
                              : false;
    if (!sentLora && !sentTcp) return core::Error::Blocked;
    char hex[33]{};
    formatReticulumDestHex(hex);
    Serial.printf("[RNS] Announce: %s <%s> (stamp=%d, lora=%d, tcp=%d, %u B)\n",
                  bsp_->settings().nodeName, hex, rnsHasDestStamp_ ? 1 : 0, sentLora ? 1 : 0,
                  sentTcp ? 1 : 0, static_cast<unsigned>(rnsLen));
    return core::Error::Ok;
  }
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
    const auto role = repeaterCfg_.enabled ? core::meshcore::NodeRole::Repeater
                                           : core::meshcore::NodeRole::Chat;
    const size_t wireLen = core::meshcore::encodeAdvertPacket(
        id_.ed25519Seed, id_.ed25519Pub, currentEpochSec(), role, bsp_->settings().nodeName, hasPos,
        latE7, lonE7, txWire_, sizeof(txWire_), zeroHop);
    if (wireLen == 0) return core::Error::InvalidArg;
    const auto err = radio_->transmit(txWire_, wireLen);
    if (err == core::Error::Ok && repeaterCfg_.enabled) {
      ++repeaterStats_.advertsSent;
      ++revision_;
    }
    return err;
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
  if (txErr == core::Error::Ok) {
    if (repeaterCfg_.enabled) {
      ++repeaterStats_.advertsSent;
      ++revision_;
    }
    if (mqttUplinkCb_ != nullptr) {
      mqttUplinkCb_(defCh->name, txWire_, wireLen, true, mqttUplinkCtx_);
    }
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
  if (txErr == core::Error::Ok) {
    if (repeaterCfg_.enabled) {
      ++repeaterStats_.advertsSent;
      ++revision_;
    }
    if (mqttUplinkCb_ != nullptr) {
      mqttUplinkCb_(defCh->name, txWire_, wireLen, true, mqttUplinkCtx_);
    }
  }
  return txErr;
}

core::Error MeshService::sendTraceroute(core::MeshProtocol proto, uint32_t targetNodeId) {
  if (!initialized_ || radio_ == nullptr) return core::Error::NotInitialized;
  if (radio_->metrics().listenOnly) return core::Error::Blocked;
  if (targetNodeId == 0U || targetNodeId == core::meshtastic::kBroadcastAddr) {
    return core::Error::InvalidArg;
  }
  if (proto != activeProtocol()) {
    return core::Error::Unsupported;
  }

  const core::MeshPeer* peer = findPeer(proto, targetNodeId);
  char targetName[28]{};
  if (peer != nullptr && peer->longName[0] != '\0') {
    copyStr(targetName, peer->longName);
  } else {
    snprintf(targetName, sizeof(targetName), "!%08lx", static_cast<unsigned long>(targetNodeId));
  }

  size_t wireLen = 0;
  uint32_t reqId = 0;
  uint32_t tag = 0;

  if (proto == core::MeshProtocol::Meshtastic) {
    syncDefaultMeshtasticChannel();
    const core::MeshChannel* defCh = findChannelById(0);
    if (defCh == nullptr) return core::Error::NotFound;
    reqId = nextPacketId();
    const uint32_t mtBitfield = radio_->okToMqtt() ? core::meshtastic::kBitfieldOkToMqtt : 0U;
    wireLen = core::meshtastic::encodeTraceroutePacket(
        id_.meshtasticNodeId, targetNodeId, reqId, 0U, *defCh, nullptr, 0, nullptr, 0, nullptr, 0,
        nullptr, 0, true, txWire_, sizeof(txWire_), 5U, mtBitfield);
  } else {
    if (peer == nullptr || !peer->hasPubKey) return core::Error::NotFound;
    tag = esp_random();
    if (tag == 0U) tag = 0x54524301U;
    const uint8_t targetHash = peer->pubKey[0];
    wireLen =
        core::meshcore::encodeTracePacket(tag, 0U, &targetHash, 1U, txWire_, sizeof(txWire_));
  }

  if (wireLen == 0) return core::Error::InvalidArg;
  const core::Error err = radio_->transmit(txWire_, wireLen);
  if (err != core::Error::Ok) return err;

  activeTrace_ = TraceResult{};
  activeTrace_.status = TraceStatus::Pending;
  activeTrace_.protocol = proto;
  activeTrace_.targetNodeId = targetNodeId;
  copyStr(activeTrace_.targetName, targetName);
  activeTrace_.startedMs = millis();
  activeTrace_.requestId = reqId;
  activeTrace_.traceTag = tag;
  ++revision_;
  Serial.printf("[%s TRACE] Sent to %s (!%08lx)\n",
                proto == core::MeshProtocol::Meshtastic ? "MESH" : "MC", targetName,
                static_cast<unsigned long>(targetNodeId));
  return core::Error::Ok;
}

void MeshService::handleTxDone(uint32_t airtimeMs, bool ok) {
  if (rnsTxStage_ != 0U && radio_ != nullptr) {
    if (rnsTxStage_ == 1U) {
      if (ok && rnsActiveSplit_.partCount == 2U && rnsActiveSplit_.part2Len > 0U) {
        // Brief 25 ms inter-fragment gap so half-duplex receivers finish SPI FIFO read of part 1
        rnsTxStage_ = 3U;
        rnsSplitPart2AtMs_ = millis() + 25U;
        return;
      }
      ok = false;
    }
    rnsTxStage_ = 0U;
    // Adaptive half-duplex turnaround gap for peer PROOF/LRPROOF replies (350..1500 ms)
    const uint32_t turnMs =
        (airtimeMs * 2U + 450U > 1500U) ? 1500U : ((airtimeMs * 2U + 450U < 350U) ? 350U : (airtimeMs * 2U + 450U));
    rnsTxCooldownUntilMs_ = millis() + turnMs;
    const uint32_t rnsSeq = rnsActiveTxMsgSeq_;
    rnsActiveTxMsgSeq_ = 0U;
    if (rnsSeq != 0U) {
      for (size_t i = 0; i < msgCount_; ++i) {
        const size_t idx = (msgHead_ + kMaxMessages - msgCount_ + i) % kMaxMessages;
        if (messages_[idx].seqId == rnsSeq) {
          messages_[idx].airtimeMs =
              static_cast<uint16_t>(airtimeMs > 65535U ? 65535U : airtimeMs);
          if (!ok) messages_[idx].failed = true;
          dirtyMessages_ = true;
          ++revision_;
          break;
        }
      }
    }
    return;
  }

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
      const bool switchedToMt =
          (rc.profile == core::RadioProfile::Meshtastic && lastRadioProfile_ != rc.profile);
      lastRadioProfile_ = rc.profile;
      lastRadioPreset_ = rc.preset;
      lastRadioSf_ = rc.sf;
      lastRadioBw_ = rc.bwHz;
      syncDefaultMeshtasticChannel();
      if (switchedToMt) {
        nextAutoMtAnnounceMs_ = nowMs + 5000U;
      }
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

  // Deferred polite Meshtastic Traceroute reply
  if (pendingTraceReply_.active &&
      static_cast<int32_t>(nowMs - pendingTraceReply_.sendAtMs) >= 0) {
    pendingTraceReply_.active = false;
    if (radio_ != nullptr && activeProtocol() == core::MeshProtocol::Meshtastic &&
        !radio_->metrics().transmitting && !radio_->metrics().listenOnly) {
      const core::MeshChannel* ch = findChannelById(pendingTraceReply_.channelId);
      if (ch == nullptr) ch = findChannelById(0);
      if (ch != nullptr) {
        const uint32_t mtBitfield =
            radio_->okToMqtt() ? core::meshtastic::kBitfieldOkToMqtt : 0U;
        const size_t n = core::meshtastic::encodeTraceroutePacket(
            id_.meshtasticNodeId, pendingTraceReply_.toNode, nextPacketId(),
            pendingTraceReply_.requestId, *ch, pendingTraceReply_.routeTowards,
            pendingTraceReply_.routeTowardsCount, pendingTraceReply_.snrTowards,
            pendingTraceReply_.snrTowardsCount, nullptr, 0, nullptr, 0, false, txWire_,
            sizeof(txWire_), 5U, mtBitfield);
        if (n > 0) {
          radio_->transmit(txWire_, n);
        }
      }
    }
  }

  // Active traceroute / MeshCore path trace timeout (15s)
  if (activeTrace_.status == TraceStatus::Pending &&
      static_cast<int32_t>(nowMs - activeTrace_.startedMs) >= 15000) {
    activeTrace_.status = TraceStatus::Timeout;
    activeTrace_.rttMs =
        static_cast<uint32_t>(static_cast<int32_t>(nowMs - activeTrace_.startedMs));
    snprintf(activeTrace_.error, sizeof(activeTrace_.error),
             "No reply within 15s (out of direct/mesh reach or busy)");
    ++revision_;
  }

  // Polite periodic Meshtastic NodeInfo (wantResponse=true) discovery on boot/switch & every 30 min
  if (activeProtocol() == core::MeshProtocol::Meshtastic && radio_ != nullptr &&
      !radio_->metrics().transmitting && !radio_->metrics().listenOnly &&
      nextAutoMtAnnounceMs_ != 0U && static_cast<int32_t>(nowMs - nextAutoMtAnnounceMs_) >= 0) {
    nextAutoMtAnnounceMs_ = nowMs + 1800000UL;  // 30 minutes
    const auto err = sendAnnounce(false);
    Serial.printf("[MESH] Auto NodeInfo discovery broadcast -> %s\n", core::errorToString(err));
  }

  // Repeater relay queue & periodic Repeater Advert beacon
  tickRepeater(nowMs);

  // Native Reticulum: persist background-mined destination stamp on Core 1, pump split TX, age links
  if (rnsStampDirtyNvs_) {
    rnsStampDirtyNvs_ = false;
    saveReticulumIdentityToNvs();
    ++revision_;
    Serial.println("[RNS] 23.5-bit destination stamp ready & saved to NVS");
  }
  const uint32_t rnsNowMs = millis();
  if (rnsTxStage_ == 3U && radio_ != nullptr && !radio_->metrics().transmitting &&
      static_cast<int32_t>(rnsNowMs - rnsSplitPart2AtMs_) >= 0) {
    rnsTxStage_ = 2U;
    rnsTxStartedMs_ = rnsNowMs;
    if (radio_->transmit(rnsActiveSplit_.part2, rnsActiveSplit_.part2Len) != core::Error::Ok) {
      rnsTxStage_ = 0U;
      rnsActiveTxMsgSeq_ = 0U;
    }
  }
  if (rnsTxStage_ != 0U && rnsTxStage_ != 3U && radio_ != nullptr &&
      !radio_->metrics().transmitting &&
      static_cast<int32_t>(rnsNowMs - rnsTxStartedMs_) >= 6500) {
    rnsTxStage_ = 0U;
    rnsActiveTxMsgSeq_ = 0U;
  }
  pumpRnsTx();
  if (rnsAutoAnnounceMin_ > 0U && nextRnsAutoAnnounceMs_ != 0U &&
      static_cast<int32_t>(rnsNowMs - nextRnsAutoAnnounceMs_) >= 0) {
    if (activeProtocol() == core::MeshProtocol::Reticulum && radio_ != nullptr &&
        radio_->metrics().transmitting) {
      nextRnsAutoAnnounceMs_ = rnsNowMs + 5000U;
    } else {
      nextRnsAutoAnnounceMs_ = rnsNowMs + static_cast<uint32_t>(rnsAutoAnnounceMin_) * 60000UL;
      if (activeProtocol() == core::MeshProtocol::Reticulum && radio_ != nullptr &&
          radio_->metrics().enabled && !radio_->metrics().listenOnly) {
        sendAnnounce(false);
        Serial.printf("[RNS] Periodic auto-announce sent (%u min)\n",
                      static_cast<unsigned>(rnsAutoAnnounceMin_));
      } else if (rnsTcpTxCb_ != nullptr) {
        sendReticulumAnnounceOverTcp();
      }
    }
  }
  for (size_t i = 0; i < kMaxRnsLinks; ++i) {
    // 420s (> RNS Link.KEEPALIVE_MAX = 360s) so 0xFF->0xFE keepalives keep links alive
    if (rnsLinks_[i].active &&
        static_cast<int32_t>(rnsNowMs - rnsLinks_[i].lastActiveMs) > 420000) {
      rnsLinks_[i].active = false;
    }
  }
  for (size_t i = 0; i < kPendingRnsProofCap; ++i) {
    if (pendingRnsProofs_[i].active &&
        static_cast<int32_t>(rnsNowMs - pendingRnsProofs_[i].sentMs) > 45000) {
      pendingRnsProofs_[i].active = false;
    }
  }
  for (size_t i = 0; i < kRnsReverseCap; ++i) {
    if (rnsReverse_[i].active &&
        static_cast<int32_t>(rnsNowMs - rnsReverse_[i].seenMs) > 90000) {
      rnsReverse_[i].active = false;
    }
  }
  if (pendingGwTcpFwd_.active &&
      static_cast<int32_t>(rnsNowMs - pendingGwTcpFwd_.queuedMs) >=
          static_cast<int32_t>(kRnsGwTcpProbeHoldMs)) {
    flushPendingGwTcpForward(nullptr);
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
      hdr.magic == kStoreMagic &&
      (hdr.version == kPeersStoreVersion || hdr.version == kPeersStoreVersionLegacy) &&
      hdr.count <= kMaxPeers) {
    const bool isLegacy = (hdr.version == kPeersStoreVersionLegacy);
    peerCount_ = 0;
    for (uint16_t i = 0; i < hdr.count; ++i) {
      core::MeshPeer p{};
      if (f.read(reinterpret_cast<uint8_t*>(&p), sizeof(p)) == sizeof(p)) {
        p.unread = 0;
        if (isLegacy) p.pinned = false;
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
  // Keep peers.bin consistent with rns_peers.bin: skip transient unpinned/unchatted TCP Reticulum peers
  auto shouldSavePeer = [&](const core::MeshPeer& p) -> bool {
    if (p.protocol != core::MeshProtocol::Reticulum) return true;
    if (p.pinned || p.unread > 0U || p.lastPreview[0] != '\0') return true;
    const ReticulumPeerInfo* rp = findRnsPeerByNodeId(p.nodeId);
    return (rp != nullptr && !rp->viaTcp);
  };
  uint16_t saveCount = 0;
  for (size_t i = 0; i < peerCount_; ++i) {
    if (shouldSavePeer(peers_[i])) ++saveCount;
  }
  File f = LittleFS.open(kPeersFile, "w");
  if (!f) return;
  FileHeader hdr{kStoreMagic, kPeersStoreVersion, saveCount};
  f.write(reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr));
  for (size_t i = 0; i < peerCount_; ++i) {
    if (shouldSavePeer(peers_[i])) {
      f.write(reinterpret_cast<const uint8_t*>(&peers_[i]), sizeof(core::MeshPeer));
    }
  }
  f.close();
  saveRnsPeersToFs();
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
        msgRoutes_[msgHead_] = MessageRoute{};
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

// ============================================================================
// Native Standalone Reticulum + LXMF Engine (Phase 2)
// ============================================================================

void MeshService::loadOrCreateReticulumIdentity() {
  Preferences prefs;
  bool loaded = false;
  StoredRnsIdentity stored{};
  if (prefs.begin(kNvsNs, false)) {
    if (prefs.isKey(kNvsRnsIdKey) &&
        prefs.getBytes(kNvsRnsIdKey, &stored, sizeof(stored)) == sizeof(stored) &&
        stored.magic == 0x524E5331U && stored.version == 1U) {
      core::reticulum::deriveReticulumIdentity(stored.x25519Priv, stored.ed25519Seed, rnsId_);
      if (stored.hasStamp != 0U && core::reticulum::verifyDestStamp(rnsId_, stored.destStamp)) {
        std::memcpy(rnsDestStamp_, stored.destStamp, sizeof(rnsDestStamp_));
        rnsHasDestStamp_ = true;
      }
      loaded = true;
    }
    if (!loaded) {
      uint8_t xPriv[32]{};
      uint8_t edSeed[32]{};
      esp_fill_random(xPriv, sizeof(xPriv));
      esp_fill_random(edSeed, sizeof(edSeed));
      core::reticulum::deriveReticulumIdentity(xPriv, edSeed, rnsId_);
      stored = StoredRnsIdentity{};
      std::memcpy(stored.x25519Priv, rnsId_.x25519Priv, 32);
      std::memcpy(stored.ed25519Seed, rnsId_.ed25519Seed, 32);
      prefs.putBytes(kNvsRnsIdKey, &stored, sizeof(stored));
    }
    prefs.end();
  }

  char hex[33]{};
  formatReticulumDestHex(hex);
  Serial.printf("[RNS] Standalone LXMF address: <%s> (stamp=%s)\n", hex,
                rnsHasDestStamp_ ? "ready" : "mining");

  if (!rnsHasDestStamp_) {
    xTaskCreatePinnedToCore(&MeshService::rnsStampMinerTask, "rns_stamp", 3072, this,
                            tskIDLE_PRIORITY + 1, nullptr, 0);
  }
}

void MeshService::saveReticulumIdentityToNvs() const {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  StoredRnsIdentity stored{};
  stored.hasStamp = rnsHasDestStamp_ ? 1U : 0U;
  std::memcpy(stored.x25519Priv, rnsId_.x25519Priv, 32);
  std::memcpy(stored.ed25519Seed, rnsId_.ed25519Seed, 32);
  std::memcpy(stored.destStamp, rnsDestStamp_, sizeof(stored.destStamp));
  prefs.putBytes(kNvsRnsIdKey, &stored, sizeof(stored));
  prefs.end();
}

void MeshService::rnsStampMinerTask(void* arg) {
  auto* self = static_cast<MeshService*>(arg);
  uint8_t material[90]{};
  core::reticulum::buildDestStampMaterial(self->rnsId_, material);
  core::crypto::Sha256 base;
  base.update(material, sizeof(material));

  uint8_t cand[core::reticulum::kDestStampLen]{};
  esp_fill_random(cand + 8, core::reticulum::kDestStampLen - 8U);
  uint64_t ctr = 0;
  for (;;) {
    for (int b = 0; b < 8; ++b) {
      cand[b] = static_cast<uint8_t>((ctr >> (b * 8)) & 0xFFU);
    }
    core::crypto::Sha256 ctx = base;
    ctx.update(cand, sizeof(cand));
    uint8_t hash[32];
    ctx.finalize(hash);
    if (core::reticulum::hashMeetsDestStamp23_5(hash)) {
      std::memcpy(self->rnsDestStamp_, cand, sizeof(cand));
      self->rnsHasDestStamp_ = true;
      self->rnsStampDirtyNvs_ = true;
      break;
    }
    ++ctr;
    if ((ctr & 0xFFFU) == 0U) {
      vTaskDelay(1);
    }
  }
  vTaskDelete(nullptr);
}

void MeshService::formatReticulumDestHex(char out[33]) const {
  core::crypto::hexEncode(rnsId_.lxmfDestHash, core::reticulum::kTruncHashLen, out, 33);
}

void MeshService::formatReticulumPubKeyHex(char out[129]) const {
  uint8_t pub64[64]{};
  std::memcpy(pub64, rnsId_.x25519Pub, 32);
  std::memcpy(pub64 + 32, rnsId_.ed25519Pub, 32);
  core::crypto::hexEncode(pub64, sizeof(pub64), out, 129);
}

bool MeshService::formatReticulumPeerHashHex(uint32_t nodeId, char out[33]) const {
  const ReticulumPeerInfo* rp = findRnsPeerByNodeId(nodeId);
  if (rp == nullptr) {
    out[0] = '\0';
    return false;
  }
  core::crypto::hexEncode(rp->destHash, core::reticulum::kTruncHashLen, out, 33);
  return true;
}

bool MeshService::isReticulumPeerViaTcp(uint32_t nodeId) const {
  const ReticulumPeerInfo* rp = findRnsPeerByNodeId(nodeId);
  return (rp != nullptr && rp->viaTcp);
}

void MeshService::clearTransientReticulumTcpPeers() {
  bool removed = false;
  size_t outIdx = 0;
  for (size_t i = 0; i < peerCount_; ++i) {
    const auto& p = peers_[i];
    const bool drop = (p.protocol == core::MeshProtocol::Reticulum && !p.pinned && p.unread == 0U &&
                       p.lastPreview[0] == '\0' &&
                       (isReticulumPeerViaTcp(p.nodeId) || findRnsPeerByNodeId(p.nodeId) == nullptr));
    if (drop) {
      removed = true;
      continue;
    }
    if (outIdx != i) {
      peers_[outIdx] = peers_[i];
    }
    ++outIdx;
  }
  peerCount_ = outIdx;

  for (size_t i = 0; i < kMaxRnsPeers; ++i) {
    if (!rnsPeers_[i].active || !rnsPeers_[i].viaTcp) continue;
    const core::MeshPeer* mp = findPeer(core::MeshProtocol::Reticulum, rnsPeers_[i].nodeId);
    if (mp == nullptr || (!mp->pinned && mp->unread == 0U && mp->lastPreview[0] == '\0')) {
      rnsPeers_[i].active = false;
      rnsPeerHasAnnRand_[i] = false;
      removed = true;
    }
  }
  if (removed) {
    ++revision_;
  }
}

size_t MeshService::reticulumPeerCount() const {
  size_t cnt = 0;
  for (size_t i = 0; i < kMaxRnsPeers; ++i) {
    if (rnsPeers_[i].active) ++cnt;
  }
  return cnt;
}

void MeshService::loadRnsPeersFromFs() {
  if (!LittleFS.exists(kRnsPeersFile)) return;
  File f = LittleFS.open(kRnsPeersFile, "r");
  if (!f) return;
  FileHeader hdr{};
  if (f.read(reinterpret_cast<uint8_t*>(&hdr), sizeof(hdr)) == sizeof(hdr) &&
      hdr.magic == kStoreMagic && hdr.version == 2U && hdr.count <= kMaxRnsPeers) {
    for (uint16_t i = 0; i < hdr.count; ++i) {
      ReticulumPeerInfo rp{};
      if (f.read(reinterpret_cast<uint8_t*>(&rp), sizeof(rp)) == sizeof(rp) && rp.active) {
        rnsPeers_[i] = rp;
      }
    }
  }
  f.close();
}

void MeshService::saveRnsPeersToFs() {
  if (!LittleFS.exists(kMeshDir)) {
    LittleFS.mkdir(kMeshDir);
  }
  // Persist LoRa peers plus any TCP peers that are pinned or have DM history
  auto shouldPersist = [&](const ReticulumPeerInfo& rp) -> bool {
    if (!rp.active) return false;
    if (!rp.viaTcp) return true;
    const core::MeshPeer* mp = findPeer(core::MeshProtocol::Reticulum, rp.nodeId);
    return (mp != nullptr && (mp->pinned || mp->unread > 0U || mp->lastPreview[0] != '\0'));
  };
  uint16_t activeCnt = 0;
  for (size_t i = 0; i < kMaxRnsPeers; ++i) {
    if (shouldPersist(rnsPeers_[i])) ++activeCnt;
  }
  File f = LittleFS.open(kRnsPeersFile, "w");
  if (!f) return;
  FileHeader hdr{kStoreMagic, 2U, activeCnt};
  f.write(reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr));
  for (size_t i = 0; i < kMaxRnsPeers; ++i) {
    if (shouldPersist(rnsPeers_[i])) {
      f.write(reinterpret_cast<const uint8_t*>(&rnsPeers_[i]), sizeof(ReticulumPeerInfo));
    }
  }
  f.close();
  saveRnsAnnCacheToFs();
}

void MeshService::loadRnsAnnCacheFromFs() {
  if (!LittleFS.exists(kRnsAnnFile)) return;
  File f = LittleFS.open(kRnsAnnFile, "r");
  if (!f) return;
  FileHeader hdr{};
  if (f.read(reinterpret_cast<uint8_t*>(&hdr), sizeof(hdr)) == sizeof(hdr) &&
      hdr.magic == kStoreMagic && hdr.version == 1U && hdr.count <= kMaxRnsLocalAnnCache) {
    for (uint16_t i = 0; i < hdr.count; ++i) {
      ReticulumCachedAnnounce ca{};
      if (f.read(reinterpret_cast<uint8_t*>(&ca), sizeof(ca)) == sizeof(ca) && ca.active &&
          ca.rawLen > 0U && ca.rawLen <= kMaxRnsAnnRaw) {
        rnsLocalAnnCache_[i] = ca;
      }
    }
  }
  f.close();
}

void MeshService::saveRnsAnnCacheToFs() {
  if (!LittleFS.exists(kMeshDir)) {
    LittleFS.mkdir(kMeshDir);
  }
  uint16_t activeCnt = 0;
  for (size_t i = 0; i < kMaxRnsLocalAnnCache; ++i) {
    if (rnsLocalAnnCache_[i].active && rnsLocalAnnCache_[i].rawLen > 0U &&
        rnsLocalAnnCache_[i].rawLen <= kMaxRnsAnnRaw) {
      ++activeCnt;
    }
  }
  File f = LittleFS.open(kRnsAnnFile, "w");
  if (!f) return;
  FileHeader hdr{kStoreMagic, 1U, activeCnt};
  f.write(reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr));
  for (size_t i = 0; i < kMaxRnsLocalAnnCache; ++i) {
    if (rnsLocalAnnCache_[i].active && rnsLocalAnnCache_[i].rawLen > 0U &&
        rnsLocalAnnCache_[i].rawLen <= kMaxRnsAnnRaw) {
      f.write(reinterpret_cast<const uint8_t*>(&rnsLocalAnnCache_[i]),
              sizeof(ReticulumCachedAnnounce));
    }
  }
  f.close();
}

void MeshService::cacheLocalRnsAnnounce(const uint8_t destHash[core::reticulum::kTruncHashLen],
                                        const uint8_t* raw,
                                        size_t len) {
  if (destHash == nullptr || raw == nullptr || len == 0U || len > kMaxRnsAnnRaw) return;
  size_t pick = kMaxRnsLocalAnnCache;
  uint32_t oldestSec = 0xFFFFFFFFU;
  for (size_t i = 0; i < kMaxRnsLocalAnnCache; ++i) {
    if (rnsLocalAnnCache_[i].active &&
        std::memcmp(rnsLocalAnnCache_[i].destHash, destHash, core::reticulum::kTruncHashLen) ==
            0) {
      pick = i;
      break;
    }
    if (!rnsLocalAnnCache_[i].active && pick == kMaxRnsLocalAnnCache) {
      pick = i;
    } else if (rnsLocalAnnCache_[i].active && rnsLocalAnnCache_[i].heardSec < oldestSec &&
               (pick == kMaxRnsLocalAnnCache || rnsLocalAnnCache_[pick].active)) {
      oldestSec = rnsLocalAnnCache_[i].heardSec;
      pick = i;
    }
  }
  if (pick >= kMaxRnsLocalAnnCache) return;
  auto& slot = rnsLocalAnnCache_[pick];
  slot.active = true;
  std::memcpy(slot.destHash, destHash, core::reticulum::kTruncHashLen);
  slot.rawLen = static_cast<uint16_t>(len);
  slot.heardSec = currentEpochSec();
  std::memcpy(slot.raw, raw, len);
  for (size_t i = 0; i < kMaxRnsPeers; ++i) {
    if (rnsPeers_[i].active &&
        std::memcmp(rnsPeers_[i].destHash, destHash, core::reticulum::kTruncHashLen) == 0) {
      rnsPeerTcpPrCacheMs_[i] = 0U;
      break;
    }
  }
}

void MeshService::invalidateLocalRnsAnnounce(
    const uint8_t destHash[core::reticulum::kTruncHashLen]) {
  if (destHash == nullptr) return;
  for (size_t i = 0; i < kMaxRnsLocalAnnCache; ++i) {
    if (rnsLocalAnnCache_[i].active &&
        std::memcmp(rnsLocalAnnCache_[i].destHash, destHash, core::reticulum::kTruncHashLen) ==
            0) {
      rnsLocalAnnCache_[i].active = false;
    }
  }
}

const MeshService::ReticulumCachedAnnounce* MeshService::findLocalRnsAnnounce(
    const uint8_t destHash[core::reticulum::kTruncHashLen]) const {
  if (destHash == nullptr) return nullptr;
  for (size_t i = 0; i < kMaxRnsLocalAnnCache; ++i) {
    if (rnsLocalAnnCache_[i].active && rnsLocalAnnCache_[i].rawLen > 0U &&
        std::memcmp(rnsLocalAnnCache_[i].destHash, destHash, core::reticulum::kTruncHashLen) ==
            0) {
      return &rnsLocalAnnCache_[i];
    }
  }
  return nullptr;
}

size_t MeshService::upliftCachedLocalAnnouncesOverTcp() {
  if (!initialized_ || !rnsGateway_ || rnsTcpTxCb_ == nullptr) return 0U;
  namespace rn = core::reticulum;
  size_t sent = 0U;
  size_t nudgedLora = 0U;
  const uint32_t nowMs = millis();
  const bool loraReady = (radio_ != nullptr && radio_->metrics().enabled &&
                          !radio_->metrics().listenOnly &&
                          radio_->config().profile == core::RadioProfile::Reticulum);
  for (size_t i = 0; i < kMaxRnsLocalAnnCache; ++i) {
    const auto& ca = rnsLocalAnnCache_[i];
    if (!ca.active || ca.rawLen == 0U || ca.rawLen > kMaxRnsAnnRaw) continue;
    size_t peerIdx = kMaxRnsPeers;
    for (size_t p = 0; p < kMaxRnsPeers; ++p) {
      if (rnsPeers_[p].active && !rnsPeers_[p].viaTcp &&
          std::memcmp(rnsPeers_[p].destHash, ca.destHash, rn::kTruncHashLen) == 0) {
        peerIdx = p;
        break;
      }
    }
    if (peerIdx >= kMaxRnsPeers) continue;
    rn::PacketView cpv{};
    if (!rn::parsePacket(ca.raw, ca.rawLen, cpv) || cpv.packetType != rn::kPktAnnounce) continue;
    // Per RNS/Transport.py:2722, unsolicited reconnect announces use context=NONE so the TCP hub
    // inserts into both path_table and announce_table cleanly (Ed25519 signature ignores context).
    cpv.context = rn::kCtxNone;
    const size_t upLen =
        rn::buildRelayedAnnounce(cpv, rnsId_.identityHash, rnsH2Scratch_, sizeof(rnsH2Scratch_));
    if (upLen > 0U && sendGatewayToTcp(rnsH2Scratch_, upLen)) {
      ++sent;
      char hex[33]{};
      core::crypto::hexEncode(ca.destHash, rn::kTruncHashLen, hex, sizeof(hex));
      Serial.printf("[RNS GW LoRa->TCP] Re-uplifted cached local announce <%s> on hub connect\n",
                    hex);
    }
    // Per RNS/Transport.py:4463-4481 (announce_prefilter), a hub that already holds the cached
    // timestamp on another interface drops identical timestamps unless announce_emitted is newer.
    // Nudge up to 2 recent local LoRa peers (60s cooldown) with a 67B LoRa PATH_REQUEST so they
    // emit a brand-new signed announce with a fresh random_blob + current timestamp.
    const bool cooldownOk =
        (rnsPeerTcpPrLoraMs_[peerIdx] == 0U ||
         static_cast<int32_t>(nowMs - rnsPeerTcpPrLoraMs_[peerIdx]) >= 60000);
    if (loraReady && nudgedLora < 2U && cooldownOk) {
      uint8_t tag[rn::kTruncHashLen]{};
      esp_fill_random(tag, sizeof(tag));
      const size_t prLen = rn::buildPathRequest(ca.destHash, rnsId_.identityHash, tag, nullptr,
                                                rnsScratch_, sizeof(rnsScratch_));
      if (prLen > 0U && sendGatewayToLoRa(rnsScratch_, prLen)) {
        rnsPeerTcpPrLoraMs_[peerIdx] = nowMs;
        ++nudgedLora;
        char hex[33]{};
        core::crypto::hexEncode(ca.destHash, rn::kTruncHashLen, hex, sizeof(hex));
        Serial.printf("[RNS GW] Nudged local LoRa peer <%s> for fresh post-reconnect announce\n",
                      hex);
      }
    }
  }
  return sent;
}

MeshService::ReticulumPeerInfo* MeshService::findRnsPeerByNodeId(uint32_t nodeId) {
  for (size_t i = 0; i < kMaxRnsPeers; ++i) {
    if (rnsPeers_[i].active && rnsPeers_[i].nodeId == nodeId) return &rnsPeers_[i];
  }
  return nullptr;
}

const MeshService::ReticulumPeerInfo* MeshService::findRnsPeerByNodeId(uint32_t nodeId) const {
  for (size_t i = 0; i < kMaxRnsPeers; ++i) {
    if (rnsPeers_[i].active && rnsPeers_[i].nodeId == nodeId) return &rnsPeers_[i];
  }
  return nullptr;
}

MeshService::ReticulumPeerInfo* MeshService::findRnsPeerByDestHash(
    const uint8_t destHash[core::reticulum::kTruncHashLen]) {
  if (destHash == nullptr) return nullptr;
  for (size_t i = 0; i < kMaxRnsPeers; ++i) {
    if (rnsPeers_[i].active &&
        std::memcmp(rnsPeers_[i].destHash, destHash, core::reticulum::kTruncHashLen) == 0) {
      return &rnsPeers_[i];
    }
  }
  return nullptr;
}

MeshService::ReticulumPeerInfo* MeshService::upsertRnsPeer(
    const uint8_t destHash[core::reticulum::kTruncHashLen],
    const uint8_t idHash[core::reticulum::kTruncHashLen],
    const uint8_t xPub[32],
    const uint8_t edPub[32],
    const uint8_t* ratchetPub,
    bool viaTcp,
    const uint8_t* transportNextHop,
    bool forceViaTcp,
    uint32_t* outEvictedNodeId,
    const uint8_t* annRandomHash,
    uint8_t stampCost) {
  if (outEvictedNodeId != nullptr) *outEvictedNodeId = 0U;
  const uint32_t nowSec = currentEpochSec();

  // 1. Update existing entry if already known
  for (size_t i = 0; i < kMaxRnsPeers; ++i) {
    if (rnsPeers_[i].active &&
        std::memcmp(rnsPeers_[i].destHash, destHash, core::reticulum::kTruncHashLen) == 0) {
      auto& rp = rnsPeers_[i];
      rnsPeerStampCost_[i] = stampCost;
      const bool allowRouteUpdate =
          !viaTcp || core::reticulum::shouldSwitchPeerRouteToTcp(
                         rp.viaTcp, rp.lastSeenSec, nowSec, forceViaTcp, 30U, rnsPeerAnnRand_[i],
                         rnsPeerHasAnnRand_[i], annRandomHash);
      if (allowRouteUpdate) {
        rp.viaTcp = viaTcp;
        if (transportNextHop != nullptr) {
          rp.hasTransportNextHop = true;
          std::memcpy(rp.transportNextHop, transportNextHop, core::reticulum::kTruncHashLen);
        } else if (!viaTcp) {
          rp.hasTransportNextHop = false;
        }
        rp.lastSeenSec = nowSec;
        if (!viaTcp && annRandomHash != nullptr) {
          std::memcpy(rnsPeerAnnRand_[i], annRandomHash, 10U);
          rnsPeerHasAnnRand_[i] = true;
        } else if (viaTcp) {
          rnsPeerHasAnnRand_[i] = false;
        }
      }
      std::memcpy(rp.identityHash, idHash, core::reticulum::kTruncHashLen);
      std::memcpy(rp.x25519Pub, xPub, 32);
      std::memcpy(rp.ed25519Pub, edPub, 32);
      if (ratchetPub != nullptr) {
        rp.hasRatchet = true;
        std::memcpy(rp.ratchetPub, ratchetPub, core::reticulum::kRatchetLen);
      }
      return &rp;
    }
  }

  // 2. For TCP-hub announces, cap transient unpinned/unchatted TCP entries so LoRa peers stay safe
  auto isProtected = [&](const ReticulumPeerInfo& rp) -> bool {
    if (!rp.active) return false;
    if (!rp.viaTcp) return true;
    const core::MeshPeer* mp = findPeer(core::MeshProtocol::Reticulum, rp.nodeId);
    return (mp != nullptr && (mp->pinned || mp->unread > 0U || mp->lastPreview[0] != '\0'));
  };

  size_t tcpTransientCount = 0;
  size_t oldestTcpIdx = kMaxRnsPeers;
  uint32_t oldestTcpTs = 0xFFFFFFFFU;
  size_t emptyIdx = kMaxRnsPeers;
  size_t oldestAnyIdx = kMaxRnsPeers;
  uint32_t oldestAnyTs = 0xFFFFFFFFU;

  for (size_t i = 0; i < kMaxRnsPeers; ++i) {
    if (!rnsPeers_[i].active) {
      if (emptyIdx == kMaxRnsPeers) emptyIdx = i;
      continue;
    }
    if (!isProtected(rnsPeers_[i])) {
      ++tcpTransientCount;
      if (rnsPeers_[i].lastSeenSec < oldestTcpTs) {
        oldestTcpTs = rnsPeers_[i].lastSeenSec;
        oldestTcpIdx = i;
      }
    }
    if (rnsPeers_[i].lastSeenSec < oldestAnyTs) {
      oldestAnyTs = rnsPeers_[i].lastSeenSec;
      oldestAnyIdx = i;
    }
  }

  size_t pick = kMaxRnsPeers;
  if (viaTcp) {
    if (emptyIdx < kMaxRnsPeers && tcpTransientCount < kMaxRnsTcpPeers) {
      pick = emptyIdx;
    } else if (oldestTcpIdx < kMaxRnsPeers) {
      pick = oldestTcpIdx;
    } else {
      return nullptr;  // All slots held by protected LoRa/pinned/chatted peers
    }
  } else {
    pick = (emptyIdx < kMaxRnsPeers)
               ? emptyIdx
               : ((oldestTcpIdx < kMaxRnsPeers) ? oldestTcpIdx : oldestAnyIdx);
  }
  if (pick >= kMaxRnsPeers) return nullptr;

  auto& rp = rnsPeers_[pick];
  if (rp.active && outEvictedNodeId != nullptr) {
    *outEvictedNodeId = rp.nodeId;
  }
  rp = ReticulumPeerInfo{};
  rp.active = true;
  rp.viaTcp = viaTcp;
  rp.nodeId = core::reticulum::destHashToNodeId(destHash);
  std::memcpy(rp.destHash, destHash, core::reticulum::kTruncHashLen);
  std::memcpy(rp.identityHash, idHash, core::reticulum::kTruncHashLen);
  if (transportNextHop != nullptr) {
    rp.hasTransportNextHop = true;
    std::memcpy(rp.transportNextHop, transportNextHop, core::reticulum::kTruncHashLen);
  }
  std::memcpy(rp.x25519Pub, xPub, 32);
  std::memcpy(rp.ed25519Pub, edPub, 32);
  if (ratchetPub != nullptr) {
    rp.hasRatchet = true;
    std::memcpy(rp.ratchetPub, ratchetPub, core::reticulum::kRatchetLen);
  }
  rp.lastSeenSec = nowSec;
  rnsPeerStampCost_[pick] = stampCost;
  if (!viaTcp && annRandomHash != nullptr) {
    std::memcpy(rnsPeerAnnRand_[pick], annRandomHash, 10U);
    rnsPeerHasAnnRand_[pick] = true;
  } else {
    rnsPeerHasAnnRand_[pick] = false;
  }
  return &rp;
}

core::MeshPeer* MeshService::upsertRnsDisplayPeer(uint32_t nodeId,
                                                  bool fromTcp,
                                                  uint32_t evictedNodeId) {
  auto isTransientDisplay = [](const core::MeshPeer& p) -> bool {
    return (p.protocol == core::MeshProtocol::Reticulum && !p.pinned && p.unread == 0U &&
            p.lastPreview[0] == '\0');
  };

  // If nodeId already exists in peers_[], clean up any evicted transient peer slot first so
  // peers_[] never accumulates orphaned Reticulum records lacking an rnsPeers_[] entry.
  size_t existingIdx = kMaxPeers;
  for (size_t i = 0; i < peerCount_; ++i) {
    if (peers_[i].protocol == core::MeshProtocol::Reticulum && peers_[i].nodeId == nodeId) {
      existingIdx = i;
      break;
    }
  }
  if (existingIdx < peerCount_) {
    if (evictedNodeId != 0U && evictedNodeId != nodeId) {
      for (size_t i = 0; i < peerCount_; ++i) {
        if (peers_[i].nodeId == evictedNodeId && isTransientDisplay(peers_[i])) {
          for (size_t j = i + 1U; j < peerCount_; ++j) {
            peers_[j - 1U] = peers_[j];
          }
          --peerCount_;
          if (existingIdx > i) --existingIdx;
          break;
        }
      }
    }
    return &peers_[existingIdx];
  }

  // Recycle the exact evicted rnsPeers_[] display slot in-place (keeps peers_[] strictly 1:1
  // with rnsPeers_[] and never displaces Meshtastic/MeshCore peers on TCP cache rollover).
  if (evictedNodeId != 0U && evictedNodeId != nodeId) {
    for (size_t i = 0; i < peerCount_; ++i) {
      if (peers_[i].nodeId == evictedNodeId && isTransientDisplay(peers_[i])) {
        peers_[i] = core::MeshPeer{};
        peers_[i].protocol = core::MeshProtocol::Reticulum;
        peers_[i].nodeId = nodeId;
        return &peers_[i];
      }
    }
  }

  if (!fromTcp) {
    return upsertPeer(core::MeshProtocol::Reticulum, nodeId, false);
  }

  // Cap transient TCP Reticulum peers inside peers_[] to kMaxRnsTcpPeers and self-heal any
  // orphaned transient Reticulum entry (lacking an rnsPeers_[] key record) before allocating.
  size_t tcpCount = 0;
  size_t oldestTcpIdx = kMaxPeers;
  uint32_t oldestTcpTs = 0xFFFFFFFFU;
  size_t orphanIdx = kMaxPeers;
  for (size_t i = 0; i < peerCount_; ++i) {
    if (!isTransientDisplay(peers_[i])) continue;
    const ReticulumPeerInfo* rp = findRnsPeerByNodeId(peers_[i].nodeId);
    if (rp == nullptr) {
      if (orphanIdx == kMaxPeers) orphanIdx = i;
      continue;
    }
    if (!rp->viaTcp) continue;
    ++tcpCount;
    if (peers_[i].lastHeardSec < oldestTcpTs) {
      oldestTcpTs = peers_[i].lastHeardSec;
      oldestTcpIdx = i;
    }
  }
  if (orphanIdx < peerCount_) {
    peers_[orphanIdx] = core::MeshPeer{};
    peers_[orphanIdx].protocol = core::MeshProtocol::Reticulum;
    peers_[orphanIdx].nodeId = nodeId;
    return &peers_[orphanIdx];
  }
  if (tcpCount >= kMaxRnsTcpPeers) {
    if (oldestTcpIdx < peerCount_) {
      peers_[oldestTcpIdx] = core::MeshPeer{};
      peers_[oldestTcpIdx].protocol = core::MeshProtocol::Reticulum;
      peers_[oldestTcpIdx].nodeId = nodeId;
      return &peers_[oldestTcpIdx];
    }
    return nullptr;
  }
  if (peerCount_ < kMaxPeers) {
    core::MeshPeer& p = peers_[peerCount_++];
    p = core::MeshPeer{};
    p.protocol = core::MeshProtocol::Reticulum;
    p.nodeId = nodeId;
    return &p;
  }

  // Table is full (e.g. 160/160 MT+MC) and TCP Reticulum peers are still below quota:
  // gently reclaim one unpinned/unread slot with no actual DM history (note: MT/MC
  // populate lastPreview for GPS/advert broadcasts, so check msgs_[] for real DMs).
  auto hasDmHistory = [this](core::MeshProtocol proto, uint32_t pid) -> bool {
    for (size_t m = 0; m < msgCount_; ++m) {
      const auto* msg = messageAt(m);
      if (msg != nullptr && !msg->isChannel && msg->protocol == proto && msg->peerNodeId == pid) {
        return true;
      }
    }
    return false;
  };
  size_t bestSlot = kMaxPeers;
  uint8_t bestTier = 255U;
  uint32_t oldestTs = 0xFFFFFFFFU;
  for (size_t i = 0; i < kMaxPeers; ++i) {
    const auto& cur = peers_[i];
    if (cur.pinned || cur.unread > 0U) continue;
    if (cur.protocol == core::MeshProtocol::Reticulum) continue;
    if (hasDmHistory(cur.protocol, cur.nodeId)) continue;
    uint8_t tier = 2U;
    if (core::isAnonymousPeerStub(cur)) {
      tier = 0U;
    } else if (cur.protocol == core::MeshProtocol::MeshCore &&
               (cur.nodeRole == 2U || cur.nodeRole == 4U)) {
      tier = 1U;
    }
    if (tier < bestTier || (tier == bestTier && cur.lastHeardSec < oldestTs)) {
      bestTier = tier;
      oldestTs = cur.lastHeardSec;
      bestSlot = i;
    }
  }
  if (bestSlot >= kMaxPeers) return nullptr;
  peers_[bestSlot] = core::MeshPeer{};
  peers_[bestSlot].protocol = core::MeshProtocol::Reticulum;
  peers_[bestSlot].nodeId = nodeId;
  return &peers_[bestSlot];
}

bool MeshService::sendReticulumTunnelSynthesizeOverTcp() {
  if (!initialized_ || rnsTcpTxCb_ == nullptr) return false;
  namespace rn = core::reticulum;
  // Deterministic 32-byte interface hash per device so the TCP Hub recognizes this gateway
  // across reboots/reconnects and restores path_table routes (RNS/Transport.py:3316).
  static constexpr char kIfPrefix[] = "offgrid-rns-tcp:";
  core::crypto::Sha256 sha;
  sha.update(reinterpret_cast<const uint8_t*>(kIfPrefix), sizeof(kIfPrefix) - 1U);
  sha.update(rnsId_.identityHash, rn::kTruncHashLen);
  uint8_t ifHash[32]{};
  sha.finalize(ifHash);

  uint8_t rand16[rn::kTruncHashLen]{};
  esp_fill_random(rand16, sizeof(rand16));
  const size_t n = rn::buildTunnelSynthesizePacket(rnsId_, ifHash, rand16, rnsScratch_,
                                                   sizeof(rnsScratch_));
  if (n == 0U) return false;
  const bool ok = rnsTcpTxCb_(rnsScratch_, n, rnsTcpTxCtx_);
  if (ok) {
    Serial.println("[RNS TCP] Sent tunnel.synthesize packet to hub");
  }
  return ok;
}

bool MeshService::sendReticulumAnnounceOverTcp() {
  if (!initialized_ || rnsTcpTxCb_ == nullptr) return false;
  uint8_t rand5[5]{};
  esp_fill_random(rand5, sizeof(rand5));
  const uint8_t* stampPtr = rnsHasDestStamp_ ? rnsDestStamp_ : nullptr;
  const size_t rnsLen = core::reticulum::buildLxmfAnnounce(
      rnsId_, bsp_->settings().nodeName, rand5, currentEpochSec(), rnsScratch_,
      sizeof(rnsScratch_), false, nullptr, stampPtr);
  if (rnsLen == 0U) return false;
  const bool ok = rnsTcpTxCb_(rnsScratch_, rnsLen, rnsTcpTxCtx_);
  if (ok && rnsGateway_) {
    // Per RNS/Interfaces/TCPInterface.py:468, hub teardowns wipe path_table entries on disconnect;
    // re-uplift cached local LoRa peer announces so inbound internet traffic resumes immediately.
    upliftCachedLocalAnnouncesOverTcp();
  }
  return ok;
}

core::Error MeshService::sendReticulumPathRequest(
    const uint8_t targetDestHash[core::reticulum::kTruncHashLen]) {
  if (!initialized_ || targetDestHash == nullptr) return core::Error::InvalidArg;
  namespace rn = core::reticulum;
  uint8_t tag[rn::kTruncHashLen]{};
  esp_fill_random(tag, sizeof(tag));
  uint8_t stamp[rn::kDestStampLen]{};
  const bool hasStamp = rn::minePrStamp15_8(targetDestHash, tag, stamp);
  const size_t n = rn::buildPathRequest(targetDestHash, rnsId_.identityHash, tag,
                                        hasStamp ? stamp : nullptr, rnsScratch_,
                                        sizeof(rnsScratch_));
  if (n == 0U) return core::Error::InvalidArg;

  bool sent = false;
  if (radio_ != nullptr && radio_->config().profile == core::RadioProfile::Reticulum &&
      radio_->metrics().enabled && !radio_->metrics().listenOnly) {
    sent = enqueueRnsTx(rnsScratch_, n, 0U) || sent;
  }
  if (rnsTcpTxCb_ != nullptr) {
    sent = rnsTcpTxCb_(rnsScratch_, n, rnsTcpTxCtx_) || sent;
  }
  if (!sent) return core::Error::Blocked;
  char hex[33]{};
  core::crypto::hexEncode(targetDestHash, rn::kTruncHashLen, hex, sizeof(hex));
  Serial.printf("[RNS] Path Request sent for <%s> (stamped=%d, %u B)\n", hex, hasStamp ? 1 : 0,
                static_cast<unsigned>(n));
  return core::Error::Ok;
}

void MeshService::recordRnsReverse(const uint8_t packetHash[core::reticulum::kFullHashLen],
                                   bool returnViaTcp) {
  size_t pick = 0;
  uint32_t oldest = 0xFFFFFFFFU;
  for (size_t i = 0; i < kRnsReverseCap; ++i) {
    if (!rnsReverse_[i].active) {
      pick = i;
      break;
    }
    if (rnsReverse_[i].seenMs < oldest) {
      oldest = rnsReverse_[i].seenMs;
      pick = i;
    }
  }
  rnsReverse_[pick].active = true;
  rnsReverse_[pick].returnViaTcp = returnViaTcp;
  std::memcpy(rnsReverse_[pick].truncPacketHash, packetHash, core::reticulum::kTruncHashLen);
  rnsReverse_[pick].seenMs = millis();
}

bool MeshService::consumeRnsReverse(const uint8_t truncHash[core::reticulum::kTruncHashLen],
                                    bool& outReturnViaTcp) {
  const uint32_t now = millis();
  for (size_t i = 0; i < kRnsReverseCap; ++i) {
    if (!rnsReverse_[i].active) continue;
    if ((now - rnsReverse_[i].seenMs) > 90000U) {
      rnsReverse_[i].active = false;
      continue;
    }
    if (std::memcmp(rnsReverse_[i].truncPacketHash, truncHash, core::reticulum::kTruncHashLen) ==
        0) {
      outReturnViaTcp = rnsReverse_[i].returnViaTcp;
      rnsReverse_[i].active = false;
      return true;
    }
  }
  return false;
}

void MeshService::recordRnsLinkRelay(const uint8_t linkId[core::reticulum::kTruncHashLen],
                                     bool fromTcp,
                                     bool toTcp) {
  const uint32_t now = millis();
  size_t pick = 0;
  uint32_t oldest = 0xFFFFFFFFU;
  for (size_t i = 0; i < kRnsLinkRelayCap; ++i) {
    if (rnsLinkRelays_[i].active &&
        std::memcmp(rnsLinkRelays_[i].linkId, linkId, core::reticulum::kTruncHashLen) == 0) {
      pick = i;
      break;
    }
    if (!rnsLinkRelays_[i].active) {
      pick = i;
      break;
    }
    if (rnsLinkRelays_[i].lastActivityMs < oldest) {
      oldest = rnsLinkRelays_[i].lastActivityMs;
      pick = i;
    }
  }
  auto& e = rnsLinkRelays_[pick];
  e.active = true;
  e.validated = false;
  e.fromTcp = fromTcp;
  e.toTcp = toTcp;
  std::memcpy(e.linkId, linkId, core::reticulum::kTruncHashLen);
  e.lastActivityMs = now;
}

MeshService::ReticulumLinkRelayEntry* MeshService::findRnsLinkRelay(
    const uint8_t linkId[core::reticulum::kTruncHashLen]) {
  const uint32_t now = millis();
  for (size_t i = 0; i < kRnsLinkRelayCap; ++i) {
    if (!rnsLinkRelays_[i].active) continue;
    if ((now - rnsLinkRelays_[i].lastActivityMs) > 300000U) {  // 5-min idle expiry
      rnsLinkRelays_[i].active = false;
      continue;
    }
    if (std::memcmp(rnsLinkRelays_[i].linkId, linkId, core::reticulum::kTruncHashLen) == 0) {
      return &rnsLinkRelays_[i];
    }
  }
  return nullptr;
}

void MeshService::recordGwPathRequest(const uint8_t destHash[core::reticulum::kTruncHashLen]) {
  const uint32_t now = millis();
  size_t pick = 0;
  uint32_t oldest = 0xFFFFFFFFU;
  for (size_t i = 0; i < kRnsGwPathReqCap; ++i) {
    if (rnsGwPathReqs_[i].active &&
        std::memcmp(rnsGwPathReqs_[i].destHash, destHash, core::reticulum::kTruncHashLen) == 0) {
      rnsGwPathReqs_[i].requestedAtMs = now;
      return;
    }
    if (!rnsGwPathReqs_[i].active || (now - rnsGwPathReqs_[i].requestedAtMs) > kRnsGwPathReqTtlMs) {
      pick = i;
      break;
    }
    if (rnsGwPathReqs_[i].requestedAtMs < oldest) {
      oldest = rnsGwPathReqs_[i].requestedAtMs;
      pick = i;
    }
  }
  rnsGwPathReqs_[pick].active = true;
  std::memcpy(rnsGwPathReqs_[pick].destHash, destHash, core::reticulum::kTruncHashLen);
  rnsGwPathReqs_[pick].requestedAtMs = now;
}

bool MeshService::hasActiveGwPathRequest(
    const uint8_t destHash[core::reticulum::kTruncHashLen]) const {
  const uint32_t now = millis();
  for (size_t i = 0; i < kRnsGwPathReqCap; ++i) {
    if (!rnsGwPathReqs_[i].active) continue;
    if ((now - rnsGwPathReqs_[i].requestedAtMs) > kRnsGwPathReqTtlMs) continue;
    if (std::memcmp(rnsGwPathReqs_[i].destHash, destHash, core::reticulum::kTruncHashLen) == 0) {
      return true;
    }
  }
  return false;
}

bool MeshService::consumeGwPathRequest(const uint8_t destHash[core::reticulum::kTruncHashLen]) {
  const uint32_t now = millis();
  for (size_t i = 0; i < kRnsGwPathReqCap; ++i) {
    if (!rnsGwPathReqs_[i].active) continue;
    if ((now - rnsGwPathReqs_[i].requestedAtMs) > kRnsGwPathReqTtlMs) {
      rnsGwPathReqs_[i].active = false;
      continue;
    }
    if (std::memcmp(rnsGwPathReqs_[i].destHash, destHash, core::reticulum::kTruncHashLen) == 0) {
      rnsGwPathReqs_[i].active = false;
      return true;
    }
  }
  return false;
}

bool MeshService::canGatewaySendToLoRa(size_t pktLen, uint32_t& outAirMs) {
  outAirMs = 0;
  if (radio_ == nullptr || !radio_->metrics().enabled || radio_->metrics().listenOnly ||
      radio_->config().profile != core::RadioProfile::Reticulum) {
    return false;
  }
  const uint32_t now = millis();
  // Guard 1: Hard per-minute gateway LoRa TX cap (max 12 frames / 60s)
  size_t recentCnt = 0;
  for (size_t i = 0; i < kRnsGwMaxLoraTxPerMin; ++i) {
    if (rnsGwLoraTxMs_[i] != 0U && (now - rnsGwLoraTxMs_[i]) < 60000U) {
      ++recentCnt;
    }
  }
  if (recentCnt >= kRnsGwMaxLoraTxPerMin) {
    ++rnsGwStats_.droppedRate;
    return false;
  }
  // Guard 2: Rolling 60s airtime duty cycle cap (default 10%)
  const auto& rc = radio_->config();
  const auto est = core::computeLinkBudget(rc.bwHz, rc.sf, rc.crDenom, rc.txPowerDbm,
                                           rc.preambleLen, pktLen, rc.crcEnabled);
  outAirMs = (est.airtimeMs > 10.0f) ? static_cast<uint32_t>(est.airtimeMs + 1.0f) : 30U;
  const uint8_t dutyPct = (repeaterCfg_.maxDutyCyclePct >= 1U) ? repeaterCfg_.maxDutyCyclePct : 10U;
  if (!dutyTracker_.canTransmit(now, outAirMs, dutyPct)) {
    ++rnsGwStats_.droppedRate;
    return false;
  }
  return true;
}

bool MeshService::sendGatewayToLoRa(const uint8_t* buf, size_t len) {
  uint32_t airMs = 0;
  if (!canGatewaySendToLoRa(len, airMs)) return false;
  if (!enqueueRnsTx(buf, len, 0U)) return false;
  const uint32_t now = millis();
  for (size_t i = 0; i < kRnsGwMaxLoraTxPerMin; ++i) {
    if (rnsGwLoraTxMs_[i] == 0U || (now - rnsGwLoraTxMs_[i]) >= 60000U) {
      rnsGwLoraTxMs_[i] = now;
      break;
    }
  }
  dutyTracker_.recordTx(now, airMs);
  ++rnsGwStats_.tcpToLora;
  ++revision_;
  return true;
}

bool MeshService::sendGatewayToTcp(const uint8_t* buf, size_t len) {
  if (rnsTcpTxCb_ == nullptr || buf == nullptr || len == 0U) return false;
  if (!rnsTcpTxCb_(buf, len, rnsTcpTxCtx_)) return false;
  ++rnsGwStats_.loraToTcp;
  ++revision_;
  return true;
}

bool MeshService::sendReticulumPathRequestOverTcp(
    const uint8_t targetDestHash[core::reticulum::kTruncHashLen]) {
  if (!initialized_ || targetDestHash == nullptr || rnsTcpTxCb_ == nullptr) return false;
  namespace rn = core::reticulum;
  uint8_t tag[rn::kTruncHashLen]{};
  esp_fill_random(tag, sizeof(tag));
  uint8_t stamp[rn::kDestStampLen]{};
  const bool hasStamp = rn::minePrStamp15_8(targetDestHash, tag, stamp, 180000U);
  const size_t n = rn::buildPathRequest(targetDestHash, rnsId_.identityHash, tag,
                                        hasStamp ? stamp : nullptr, rnsScratch_,
                                        sizeof(rnsScratch_));
  if (n == 0U || !rnsTcpTxCb_(rnsScratch_, n, rnsTcpTxCtx_)) return false;
  ++rnsGwStats_.pathRequests;
  ++revision_;
  char hex[33]{};
  core::crypto::hexEncode(targetDestHash, rn::kTruncHashLen, hex, sizeof(hex));
  Serial.printf("[RNS GW TCP PR] Auto-probed TCP path for <%s> (stamped=%d, %u B, 0 LoRa TX)\n",
                hex, hasStamp ? 1 : 0, static_cast<unsigned>(n));
  return true;
}

bool MeshService::flushPendingGwTcpForward(const uint8_t* freshNextHopOrNull) {
  if (!pendingGwTcpFwd_.active) return false;
  namespace rn = core::reticulum;
  size_t len = pendingGwTcpFwd_.len;
  const uint8_t* hop = freshNextHopOrNull;
  if (hop == nullptr && hasRnsTcpHubTransportId_) hop = rnsTcpHubTransportId_;
  if (hop != nullptr) {
    rn::updateForwardedPacketNextHop(pendingGwTcpFwd_.raw, len, sizeof(pendingGwTcpFwd_.raw), hop);
  }
  const bool sent = sendGatewayToTcp(pendingGwTcpFwd_.raw, len);
  if (sent) {
    if (pendingGwTcpFwd_.isLinkReq) {
      recordRnsLinkRelay(pendingGwTcpFwd_.linkId, false, true);
    } else {
      recordRnsReverse(pendingGwTcpFwd_.packetHash, false);
    }
    Serial.printf("[RNS GW] Flushed held %s LoRa->TCP (hops %u->%u, %s)\n",
                  pendingGwTcpFwd_.isLinkReq ? "LINKREQ" : "DATA",
                  static_cast<unsigned>(pendingGwTcpFwd_.hops),
                  static_cast<unsigned>(pendingGwTcpFwd_.hops + 1U),
                  freshNextHopOrNull != nullptr ? "path healed" : "timeout fallback");
  }
  pendingGwTcpFwd_.active = false;
  return sent;
}

bool MeshService::enqueueRnsTx(const uint8_t* rnsRaw, size_t len, uint32_t msgSeqId) {
  if (rnsRaw == nullptr || len == 0U || len > core::reticulum::kMtu) return false;
  if (rnsTxCount_ >= kRnsTxQueueCap) return false;
  PendingRnsTx& slot = rnsTxQueue_[rnsTxTail_];
  slot.len = static_cast<uint16_t>(len);
  slot.msgSeqId = msgSeqId;
  std::memcpy(slot.raw, rnsRaw, len);
  rnsTxTail_ = (rnsTxTail_ + 1U) % kRnsTxQueueCap;
  ++rnsTxCount_;
  pumpRnsTx();
  return true;
}

void MeshService::pumpRnsTx() {
  if (!initialized_ || radio_ == nullptr || rnsTxStage_ != 0U || rnsTxCount_ == 0U) return;
  if (radio_->config().profile != core::RadioProfile::Reticulum) return;
  if (radio_->metrics().transmitting || !radio_->metrics().enabled) return;
  if (rnsTxCooldownUntilMs_ != 0U &&
      static_cast<int32_t>(millis() - rnsTxCooldownUntilMs_) < 0) {
    return;
  }

  const PendingRnsTx slot = rnsTxQueue_[rnsTxHead_];
  rnsTxHead_ = (rnsTxHead_ + 1U) % kRnsTxQueueCap;
  --rnsTxCount_;

  if (radio_->metrics().listenOnly) return;

  const uint8_t seq = static_cast<uint8_t>(esp_random() & 0x0FU);
  if (!core::rnode::buildAirFrames(slot.raw, slot.len, seq, false, rnsActiveSplit_)) return;

  rnsTxStage_ = (rnsActiveSplit_.partCount == 2U) ? 1U : 2U;
  rnsTxStartedMs_ = millis();
  rnsActiveTxMsgSeq_ = slot.msgSeqId;
  if (radio_->transmit(rnsActiveSplit_.part1, rnsActiveSplit_.part1Len) != core::Error::Ok) {
    rnsTxStage_ = 0U;
    rnsActiveTxMsgSeq_ = 0U;
  }
}

void MeshService::trackRnsProof(uint32_t msgSeqId,
                                uint32_t peerNodeId,
                                const uint8_t packetHash[32]) {
  size_t pick = 0;
  uint32_t oldest = 0xFFFFFFFFU;
  for (size_t i = 0; i < kPendingRnsProofCap; ++i) {
    if (!pendingRnsProofs_[i].active) {
      pick = i;
      break;
    }
    if (pendingRnsProofs_[i].sentMs < oldest) {
      oldest = pendingRnsProofs_[i].sentMs;
      pick = i;
    }
  }
  auto& e = pendingRnsProofs_[pick];
  e.active = true;
  e.msgSeqId = msgSeqId;
  e.peerNodeId = peerNodeId;
  e.sentMs = millis();
  std::memcpy(e.packetHash, packetHash, 32);
}

void MeshService::handleReticulumRx(const radio::RadioPacket& pkt) {
  if (!rnsReassembler_.feedAirPacket(pkt.data, pkt.len, pkt.rssiDbm, pkt.snrDb, false)) {
    return;
  }
  handleReticulumPacket(rnsReassembler_.payload(), rnsReassembler_.payloadLen(),
                        rnsReassembler_.rssiDbm(), rnsReassembler_.snrDb(), false);
}

void MeshService::handleReticulumTcpPacket(const uint8_t* raw, size_t len) {
  if (!initialized_ || raw == nullptr || len == 0U) return;
  handleReticulumPacket(raw, len, 0.0f, 0.0f, true);
}

void MeshService::deliverIncomingLxmf(const core::reticulum::LxmfParsed& lx,
                                      float rssiDbm,
                                      float snrDb,
                                      uint8_t hops,
                                      bool fromTcp) {
  const uint32_t peerNodeId = core::reticulum::destHashToNodeId(lx.sourceHash);
  core::MeshPeer* peer = upsertRnsDisplayPeer(peerNodeId, fromTcp);
  if (peer != nullptr) {
    peer->lastRssiDbm = fromTcp ? 0.0f : rssiDbm;
    peer->lastSnrDb = fromTcp ? 0.0f : snrDb;
    peer->lastHops = hops;
    peer->lastHeardSec = currentEpochSec();
    if (peer->longName[0] == '\0') {
      snprintf(peer->longName, sizeof(peer->longName), "RNS %08lx",
               static_cast<unsigned long>(peerNodeId));
      formatShortFromName(peer->longName, peerNodeId, peer->shortName);
    }
    if (!(selectedThread_.protocol == core::MeshProtocol::Reticulum && !selectedThread_.isChannel &&
          selectedThread_.peerNodeId == peerNodeId)) {
      ++peer->unread;
    }
    formatPreview(peer->lastPreview, "", lx.text);
    dirtyPeers_ = true;
  }

  core::MeshMessage msg{};
  msg.protocol = core::MeshProtocol::Reticulum;
  msg.isChannel = false;
  msg.viaMqtt = fromTcp;
  msg.peerNodeId = peerNodeId;
  msg.packetId = core::reticulum::destHashToNodeId(lx.messageHash);
  msg.timestampSec = (lx.timestampSec > 1700000000U) ? lx.timestampSec : currentEpochSec();
  msg.rssiDbm = fromTcp ? 0.0f : rssiDbm;
  msg.snrDb = fromTcp ? 0.0f : snrDb;
  msg.hops = hops;
  msg.outgoing = false;
  msg.pkiEncrypted = true;
  if (peer != nullptr && peer->longName[0] != '\0') {
    copyStr(msg.senderName, peer->longName);
  } else {
    snprintf(msg.senderName, sizeof(msg.senderName), "RNS %08lx",
             static_cast<unsigned long>(peerNodeId));
  }
  if (lx.title[0] != '\0') {
    snprintf(msg.text, sizeof(msg.text), "[%s] %s", lx.title, lx.text);
  } else {
    copyStr(msg.text, lx.text);
  }
  appendMessage(msg);

  // Auto-fetch sender's public keys & route if we just received a DM from an unknown Reticulum
  // peer (e.g. Node AF50 over LoRa gateway) so replying works immediately without manual Find Peer.
  if (findRnsPeerByDestHash(lx.sourceHash) == nullptr) {
    const uint32_t nowMs = millis();
    const bool sameRecent =
        (lastAutoPrMs_ != 0U &&
         std::memcmp(lastAutoPrHash_, lx.sourceHash, core::reticulum::kTruncHashLen) == 0 &&
         (nowMs - lastAutoPrMs_) < 30000U);
    if (!sameRecent) {
      std::memcpy(lastAutoPrHash_, lx.sourceHash, core::reticulum::kTruncHashLen);
      lastAutoPrMs_ = nowMs;
      sendReticulumPathRequest(lx.sourceHash);
    }
  }
  Serial.printf("[RNS LXMF %s] from=%s sig=%s hops=%u: %s\n", fromTcp ? "TCP" : "LORA",
                msg.senderName,
                lx.signatureChecked ? (lx.signatureValid ? "OK" : "BAD") : "UNVERIFIED",
                static_cast<unsigned>(hops), msg.text);
  if (msgCb_ != nullptr) {
    msgCb_(msg, msgCtx_);
  }
}

void MeshService::handleReticulumPacket(const uint8_t* raw,
                                        size_t len,
                                        float rssiDbm,
                                        float snrDb,
                                        bool fromTcp) {
  namespace rn = core::reticulum;
  rn::PacketView pv{};
  if (!rn::parsePacket(raw, len, pv)) return;

  const bool isRequestedGwPathResp =
      fromTcp && rnsGateway_ && pv.packetType == rn::kPktAnnounce &&
      hasActiveGwPathRequest(pv.destHash);
  const bool isPendingGwTcpFwdResp =
      fromTcp && rnsGateway_ && pv.packetType == rn::kPktAnnounce && pendingGwTcpFwd_.active &&
      std::memcmp(pendingGwTcpFwd_.destHash, pv.destHash, rn::kTruncHashLen) == 0;
  const uint32_t dedupA = rn::destHashToNodeId(pv.packetHash);
  const uint32_t dedupB = rn::destHashToNodeId(pv.packetHash + 4);
  if (!isRequestedGwPathResp && !isPendingGwTcpFwdResp && isDuplicate(dedupA, dedupB)) return;

  auto sendReplyRaw = [&](const uint8_t* buf, size_t n) {
    if (n == 0U) return;
    if (fromTcp) {
      if (rnsTcpTxCb_ != nullptr) rnsTcpTxCb_(buf, n, rnsTcpTxCtx_);
    } else {
      // Give the sender's half-duplex SX1262 + FEM a brief 120 ms window to settle back into RX
      // mode (and let RadioService::handleDio1Event finish) before transmitting our PROOF/LRPROOF.
      const uint32_t minReadyMs = millis() + 120U;
      if (rnsTxCooldownUntilMs_ == 0U ||
          static_cast<int32_t>(minReadyMs - rnsTxCooldownUntilMs_) > 0) {
        rnsTxCooldownUntilMs_ = minReadyMs;
      }
      enqueueRnsTx(buf, n, 0U);
    }
  };

  const bool loraReady = (radio_ != nullptr && radio_->metrics().enabled &&
                          !radio_->metrics().listenOnly &&
                          radio_->config().profile == core::RadioProfile::Reticulum);
  // Opt-in multi-hop LoRa-to-LoRa Reticulum Transport Relay (OFF by default)
  const bool canLoRaRelay = !fromTcp && repeaterCfg_.enabled && rnsLoRaRelay_ && loraReady;
  // Opt-in selective LoRa <-> TCP Hub Gateway (OFF by default, never floods TCP announces onto LoRa)
  const bool canGateway = rnsGateway_ && rnsTcpTxCb_ != nullptr && loraReady;

  // 1. ANNOUNCE -> verify signature + destination hash, learn peer keys & display name
  if (pv.packetType == rn::kPktAnnounce) {
    rn::AnnounceView ann{};
    if (!rn::parseAndVerifyAnnounce(pv, ann)) return;
    if (fromTcp && pv.hasTransportId) {
      std::memcpy(rnsTcpHubTransportId_, pv.transportId, rn::kTruncHashLen);
      hasRnsTcpHubTransportId_ = true;
    }
    if (std::memcmp(ann.destHash, rnsId_.lxmfDestHash, rn::kTruncHashLen) == 0) return;

    if (ann.isLxmfDelivery) {
      const ReticulumPeerInfo* prevRp = findRnsPeerByDestHash(ann.destHash);
      const bool wasLora = (prevRp != nullptr && !prevRp->viaTcp);
      const uint8_t* nextHop = pv.hasTransportId ? pv.transportId : nullptr;
      uint32_t evictedNodeId = 0U;
      ReticulumPeerInfo* rp =
          upsertRnsPeer(ann.destHash, ann.identityHash, ann.x25519Pub, ann.ed25519Pub,
                        ann.hasRatchet ? ann.ratchetPub : nullptr, fromTcp, nextHop,
                        isRequestedGwPathResp || isPendingGwTcpFwdResp, &evictedNodeId,
                        ann.randomHash, ann.stampCost);
      if (rp != nullptr) {
        if (wasLora && rp->viaTcp) {
          invalidateLocalRnsAnnounce(ann.destHash);
          dirtyPeers_ = true;  // Flush stale LoRa route out of /rns_peers.bin
        }
        if (!fromTcp) {
          cacheLocalRnsAnnounce(ann.destHash, raw, len);
        }
        const uint32_t nodeId = rn::destHashToNodeId(ann.destHash);
        core::MeshPeer* peer = upsertRnsDisplayPeer(nodeId, fromTcp, evictedNodeId);
        if (peer != nullptr) {
          std::memcpy(peer->pubKey, ann.ed25519Pub, 32);
          peer->hasPubKey = true;
          peer->pubHash = ann.destHash[0];
          peer->nodeRole = 1;
          if (ann.displayName[0] != '\0') {
            copyStr(peer->longName, ann.displayName);
          } else if (peer->longName[0] == '\0') {
            snprintf(peer->longName, sizeof(peer->longName), "RNS %08lx",
                     static_cast<unsigned long>(nodeId));
          }
          formatShortFromName(peer->longName, nodeId, peer->shortName);
          if (!fromTcp || rp->viaTcp) {
            peer->lastRssiDbm = rp->viaTcp ? 0.0f : rssiDbm;
            peer->lastSnrDb = rp->viaTcp ? 0.0f : snrDb;
            peer->lastHops = ann.hops;
            peer->lastHeardSec = currentEpochSec();
          }
          if (!fromTcp) {
            dirtyPeers_ = true;
          }
          ++revision_;
          if (!fromTcp && peerUpdatedCb_ != nullptr) {
            peerUpdatedCb_(*peer, peerUpdatedCtx_);
          }
          if (!fromTcp) {
            char hex[33]{};
            core::crypto::hexEncode(ann.destHash, rn::kTruncHashLen, hex, sizeof(hex));
            Serial.printf("[RNS ANNOUNCE LORA] %s <%s> hops=%u rssi=%.1f snr=%.1f\n",
                          peer->longName, hex, static_cast<unsigned>(ann.hops),
                          static_cast<double>(rssiDbm), static_cast<double>(snrDb));
          }
        }
      }
    }

    // 1a. Gateway LoRa -> TCP uplink of local LoRa announces (0 LoRa airtime; lets cross-country find local LoRa peers!)
    // Use context=NONE per RNS/Transport.py:2722,2820,2867 so the TCP Hub both answers any waiting
    // discovery PATH_REQUEST, inserts into path_table + tunnels, and rebroadcasts to remote peers.
    if (!fromTcp && canGateway && pv.hops < 64U) {
      rn::PacketView upPv = pv;
      upPv.context = rn::kCtxNone;
      const size_t upLen =
          rn::buildRelayedAnnounce(upPv, rnsId_.identityHash, rnsH2Scratch_, sizeof(rnsH2Scratch_));
      if (upLen > 0U && sendGatewayToTcp(rnsH2Scratch_, upLen)) {
        char hex[33]{};
        core::crypto::hexEncode(ann.destHash, rn::kTruncHashLen, hex, sizeof(hex));
        Serial.printf("[RNS GW LoRa->TCP] Uplifted local announce <%s> (hops %u->%u)\n", hex,
                      static_cast<unsigned>(pv.hops), static_cast<unsigned>(pv.hops + 1U));
      }
    }

    // 1b. Gateway TCP -> LoRa TARGETED Path-Response ONLY (NEVER floods unsolicited TCP announces onto LoRa!)
    if (fromTcp && canGateway && pendingGwTcpFwd_.active &&
        std::memcmp(pendingGwTcpFwd_.destHash, ann.destHash, rn::kTruncHashLen) == 0) {
      const uint8_t* freshHop =
          pv.hasTransportId ? pv.transportId
                            : (hasRnsTcpHubTransportId_ ? rnsTcpHubTransportId_ : nullptr);
      flushPendingGwTcpForward(freshHop);
    }
    if (fromTcp && canGateway && consumeGwPathRequest(ann.destHash)) {
      const size_t prLen = rn::buildRelayedAnnounce(pv, rnsId_.identityHash, rnsH2Scratch_,
                                                    sizeof(rnsH2Scratch_), true);
      if (prLen > 0U && sendGatewayToLoRa(rnsH2Scratch_, prLen)) {
        ++rnsGwStats_.pathResponses;
        char hex[33]{};
        core::crypto::hexEncode(ann.destHash, rn::kTruncHashLen, hex, sizeof(hex));
        Serial.printf("[RNS GW TCP->LoRa] Relayed requested PATH_RESPONSE <%s> (hops %u->%u)\n",
                      hex, static_cast<unsigned>(pv.hops), static_cast<unsigned>(pv.hops + 1U));
      }
    }

    // 1c. Opt-in multi-hop LoRa-to-LoRa Reticulum Transport Relay for announces
    if (canLoRaRelay && pv.hops < repeaterCfg_.maxFloodHops) {
      const size_t relLen =
          rn::buildRelayedAnnounce(pv, rnsId_.identityHash, rnsH2Scratch_, sizeof(rnsH2Scratch_));
      if (relLen > 0U) {
        const auto& rc = radio_->config();
        const auto est = core::computeLinkBudget(rc.bwHz, rc.sf, rc.crDenom, rc.txPowerDbm,
                                                 rc.preambleLen, relLen, rc.crcEnabled);
        const uint32_t airMs = (est.airtimeMs > 10.0f) ? static_cast<uint32_t>(est.airtimeMs + 1.0f)
                                                       : 30U;
        if (dutyTracker_.canTransmit(millis(), airMs, repeaterCfg_.maxDutyCyclePct)) {
          if (enqueueRnsTx(rnsH2Scratch_, relLen, 0U)) {
            dutyTracker_.recordTx(millis(), airMs);
            ++repeaterStats_.relayedFlood;
            Serial.printf("[RNS RELAY] Flooded announce (hops %u->%u)\n",
                          static_cast<unsigned>(pv.hops), static_cast<unsigned>(pv.hops + 1U));
          }
        } else {
          ++repeaterStats_.droppedDuty;
        }
      }
    }
    return;
  }

  // 2. HEADER_2 Transport Forwarding addressed to our transportId (LoRa<->LoRa Relay OR LoRa<->TCP Gateway)
  if ((canLoRaRelay || canGateway) && pv.hasTransportId &&
      std::memcmp(pv.transportId, rnsId_.identityHash, rn::kTruncHashLen) == 0 &&
      (pv.packetType == rn::kPktData || pv.packetType == rn::kPktLinkRequest)) {
    const ReticulumPeerInfo* dstPeer = findRnsPeerByDestHash(pv.destHash);
    bool routeToTcp = false;
    bool routeToLora = false;
    const uint8_t* nextHop = nullptr;

    if (!fromTcp) {
      const auto action = rn::decideGatewayForwardFromLoRa(
          canLoRaRelay, canGateway, dstPeer != nullptr,
          dstPeer != nullptr ? dstPeer->viaTcp : false,
          dstPeer != nullptr ? dstPeer->lastSeenSec : 0U, currentEpochSec());
      if (action == rn::GatewayLoRaForwardAction::ForwardLoRa) {
        routeToLora = true;
        nextHop = (dstPeer != nullptr && dstPeer->hasTransportNextHop) ? dstPeer->transportNextHop
                                                                       : nullptr;
      } else if (action == rn::GatewayLoRaForwardAction::ForwardTcp) {
        // Targeted LoRa -> TCP outbound: use peer's TCP next-hop only when peer is a TCP route;
        // never copy a stale LoRa next-hop onto a TCP-bound frame.
        if (dstPeer != nullptr && dstPeer->viaTcp && dstPeer->hasTransportNextHop) {
          nextHop = dstPeer->transportNextHop;
        } else if (hasRnsTcpHubTransportId_) {
          nextHop = rnsTcpHubTransportId_;
        }
        routeToTcp = true;
      }
    } else if (canGateway && dstPeer != nullptr && !dstPeer->viaTcp) {
      // Targeted TCP -> LoRa inbound ONLY for known local LoRa peers!
      routeToLora = true;
      nextHop = dstPeer->hasTransportNextHop ? dstPeer->transportNextHop : nullptr;
    }

    if (routeToTcp || routeToLora) {
      const bool crossBoundary = (fromTcp != routeToTcp);
      const size_t fwdLen = rn::buildForwardedTransportPacket(
          pv, nextHop, rnsH2Scratch_, sizeof(rnsH2Scratch_), crossBoundary);
      if (fwdLen > 0U) {
        bool sent = false;
        if (routeToTcp) {
          const uint32_t nowMs = millis();
          const bool sameProbeTarget =
              (lastGwTcpProbeMs_ != 0U &&
               std::memcmp(lastGwTcpProbeHash_, pv.destHash, rn::kTruncHashLen) == 0);
          const bool shouldProbe =
              !fromTcp &&
              rn::shouldProbeTcpPathBeforeGatewayForward(
                  dstPeer != nullptr, dstPeer != nullptr ? dstPeer->viaTcp : false,
                  dstPeer != nullptr ? dstPeer->lastSeenSec : 0U, currentEpochSec(), nowMs,
                  lastGwTcpProbeMs_, sameProbeTarget);
          if (shouldProbe) {
            // Hold packet briefly while probing TCP path so the hub learns the peer's live
            // socket BEFORE seeing this packet_hash (prevents Transport.py:2339 hashlist poison).
            if (pendingGwTcpFwd_.active) {
              flushPendingGwTcpForward(nullptr);
            }
            pendingGwTcpFwd_ = PendingGwTcpFwd{};
            pendingGwTcpFwd_.active = true;
            pendingGwTcpFwd_.isLinkReq = (pv.packetType == rn::kPktLinkRequest);
            pendingGwTcpFwd_.hops = pv.hops;
            pendingGwTcpFwd_.len = static_cast<uint16_t>(fwdLen);
            pendingGwTcpFwd_.queuedMs = nowMs;
            std::memcpy(pendingGwTcpFwd_.destHash, pv.destHash, rn::kTruncHashLen);
            std::memcpy(pendingGwTcpFwd_.packetHash, pv.packetHash, rn::kFullHashLen);
            std::memcpy(pendingGwTcpFwd_.raw, rnsH2Scratch_, fwdLen);
            if (pendingGwTcpFwd_.isLinkReq) {
              rn::LinkRequestView lrv{};
              if (rn::parseLinkRequest(raw, len, pv, lrv)) {
                std::memcpy(pendingGwTcpFwd_.linkId, lrv.linkId, rn::kTruncHashLen);
              }
            }
            std::memcpy(lastGwTcpProbeHash_, pv.destHash, rn::kTruncHashLen);
            lastGwTcpProbeMs_ = nowMs;
            if (!sendReticulumPathRequestOverTcp(pv.destHash)) {
              flushPendingGwTcpForward(nullptr);
            }
            return;
          }
          sent = sendGatewayToTcp(rnsH2Scratch_, fwdLen);
        } else if (fromTcp) {
          sent = sendGatewayToLoRa(rnsH2Scratch_, fwdLen);
        } else {
          const auto& rc = radio_->config();
          const auto est = core::computeLinkBudget(rc.bwHz, rc.sf, rc.crDenom, rc.txPowerDbm,
                                                   rc.preambleLen, fwdLen, rc.crcEnabled);
          const uint32_t airMs =
              (est.airtimeMs > 10.0f) ? static_cast<uint32_t>(est.airtimeMs + 1.0f) : 30U;
          if (dutyTracker_.canTransmit(millis(), airMs, repeaterCfg_.maxDutyCyclePct) &&
              enqueueRnsTx(rnsH2Scratch_, fwdLen, 0U)) {
            dutyTracker_.recordTx(millis(), airMs);
            ++repeaterStats_.relayedDirect;
            sent = true;
          }
        }
        if (sent) {
          if (pv.packetType == rn::kPktLinkRequest) {
            rn::LinkRequestView lrv{};
            if (rn::parseLinkRequest(raw, len, pv, lrv)) {
              recordRnsLinkRelay(lrv.linkId, fromTcp, routeToTcp);
            }
          } else {
            recordRnsReverse(pv.packetHash, fromTcp);
          }
          Serial.printf("[RNS %s] Forwarded %s %s->%s (hops %u->%u)\n",
                        crossBoundary ? "GW" : "RELAY",
                        pv.packetType == rn::kPktData ? "DATA" : "LINKREQ",
                        fromTcp ? "TCP" : "LoRa", routeToTcp ? "TCP" : "LoRa",
                        static_cast<unsigned>(pv.hops), static_cast<unsigned>(pv.hops + 1U));
        }
      }
    }
    return;
  }

  // 3. PATH REQUEST: answer if for us, or bridge local LoRa path request up to TCP Hub if Gateway ON
  uint8_t prTarget[rn::kTruncHashLen]{};
  if (rn::parsePathRequest(pv, prTarget)) {
    if (std::memcmp(prTarget, rnsId_.lxmfDestHash, rn::kTruncHashLen) == 0) {
      uint8_t rand5[5]{};
      esp_fill_random(rand5, sizeof(rand5));
      const uint8_t* stampPtr = rnsHasDestStamp_ ? rnsDestStamp_ : nullptr;
      const size_t n = rn::buildLxmfAnnounce(rnsId_, bsp_->settings().nodeName, rand5,
                                             currentEpochSec(), rnsScratch_, sizeof(rnsScratch_),
                                             true, nullptr, stampPtr);
      if (n > 0U) {
        sendReplyRaw(rnsScratch_, n);
        Serial.printf("[RNS %s] Answered path request for our LXMF destination\n",
                      fromTcp ? "TCP" : "LORA");
      }
      return;
    }
    if (!fromTcp && canGateway) {
      recordGwPathRequest(prTarget);
      const size_t upLen = rn::buildIncrementedHopPacket(raw, len, rnsH2Scratch_, sizeof(rnsH2Scratch_));
      if (upLen > 0U && sendGatewayToTcp(rnsH2Scratch_, upLen)) {
        ++rnsGwStats_.pathRequests;
        char hex[33]{};
        core::crypto::hexEncode(prTarget, rn::kTruncHashLen, hex, sizeof(hex));
        Serial.printf("[RNS GW LoRa->TCP] Forwarded PATH_REQUEST for <%s>\n", hex);
      }
    } else if (fromTcp && canGateway) {
      // Per official RNS 1.6.2 RNS/Transport.py (path_request): answer TCP PATH_REQUESTs for
      // known local LoRa peers immediately from cached signed announces (0 LoRa airtime), or
      // forward at most one rate-limited LoRa PATH_REQUEST if uncached / stale random_blob.
      size_t peerIdx = kMaxRnsPeers;
      for (size_t i = 0; i < kMaxRnsPeers; ++i) {
        if (rnsPeers_[i].active && !rnsPeers_[i].viaTcp &&
            std::memcmp(rnsPeers_[i].destHash, prTarget, rn::kTruncHashLen) == 0) {
          peerIdx = i;
          break;
        }
      }
      if (peerIdx < kMaxRnsPeers) {
        const ReticulumCachedAnnounce* ca = findLocalRnsAnnounce(prTarget);
        const uint32_t nowSec = currentEpochSec();
        const bool recentUnCached =
            (ca == nullptr && rnsPeers_[peerIdx].lastSeenSec > 0U &&
             nowSec >= rnsPeers_[peerIdx].lastSeenSec &&
             (nowSec - rnsPeers_[peerIdx].lastSeenSec) <= 3600U);
        const bool eligibleLocalPeer = (ca != nullptr) || recentUnCached;
        const uint32_t nowMs = millis();
        const auto action = rn::decideGatewayTcpPathRequest(
            eligibleLocalPeer, ca != nullptr, nowMs, rnsPeerTcpPrCacheMs_[peerIdx],
            rnsPeerTcpPrLoraMs_[peerIdx]);
        if (action == rn::GatewayTcpPrAction::AnswerFromCache && ca != nullptr) {
          rn::PacketView cpv{};
          if (rn::parsePacket(ca->raw, ca->rawLen, cpv) && cpv.packetType == rn::kPktAnnounce) {
            const size_t prLen = rn::buildRelayedAnnounce(
                cpv, rnsId_.identityHash, rnsH2Scratch_, sizeof(rnsH2Scratch_), true);
            if (prLen > 0U && sendGatewayToTcp(rnsH2Scratch_, prLen)) {
              rnsPeerTcpPrCacheMs_[peerIdx] = nowMs;
              char hex[33]{};
              core::crypto::hexEncode(prTarget, rn::kTruncHashLen, hex, sizeof(hex));
              Serial.printf("[RNS GW TCP] Answered PATH_REQUEST for local peer <%s> from cache\n",
                            hex);
            }
          }
        } else if (action == rn::GatewayTcpPrAction::ForwardToLoRa) {
          const size_t fwdLen =
              rn::buildIncrementedHopPacket(raw, len, rnsH2Scratch_, sizeof(rnsH2Scratch_));
          if (fwdLen > 0U && sendGatewayToLoRa(rnsH2Scratch_, fwdLen)) {
            rnsPeerTcpPrLoraMs_[peerIdx] = nowMs;
            char hex[33]{};
            core::crypto::hexEncode(prTarget, rn::kTruncHashLen, hex, sizeof(hex));
            Serial.printf("[RNS GW TCP->LoRa] Forwarded targeted PATH_REQUEST for local <%s>\n",
                          hex);
          }
        }
      }
    }
    return;
  }

  // 4. LINKREQUEST addressed to our LXMF destination -> accept incoming Link for DIRECT LXMF
  if (pv.packetType == rn::kPktLinkRequest &&
      std::memcmp(pv.destHash, rnsId_.lxmfDestHash, rn::kTruncHashLen) == 0) {
    rn::LinkRequestView req{};
    if (!rn::parseLinkRequest(raw, len, pv, req)) return;
    size_t pick = 0;
    uint32_t oldest = 0xFFFFFFFFU;
    for (size_t i = 0; i < kMaxRnsLinks; ++i) {
      if (!rnsLinks_[i].active) {
        pick = i;
        break;
      }
      if (rnsLinks_[i].lastActiveMs < oldest) {
        oldest = rnsLinks_[i].lastActiveMs;
        pick = i;
      }
    }
    uint8_t ephPriv[32]{};
    esp_fill_random(ephPriv, sizeof(ephPriv));
    auto& slot = rnsLinks_[pick];
    size_t keyLen = 0;
    const size_t prfLen = rn::buildLinkProofAndDeriveKey(rnsId_, req, ephPriv, slot.derivedKey,
                                                         keyLen, rnsScratch_, sizeof(rnsScratch_));
    if (prfLen > 0U && keyLen > 0U) {
      slot.active = true;
      slot.viaTcp = fromTcp;
      std::memcpy(slot.linkId, req.linkId, rn::kTruncHashLen);
      slot.derivedKeyLen = static_cast<uint8_t>(keyLen);
      slot.lastActiveMs = millis();
      sendReplyRaw(rnsScratch_, prfLen);
      Serial.printf("[RNS LINK %s] Accepted incoming Link request, LRPROOF sent\n",
                    fromTcp ? "TCP" : "LORA");
    }
    return;
  }

  // 5. DATA: Opportunistic SINGLE LXMF addressed to our LXMF destination
  if (pv.packetType == rn::kPktData && pv.destType == rn::kDestSingle &&
      std::memcmp(pv.destHash, rnsId_.lxmfDestHash, rn::kTruncHashLen) == 0) {
    size_t decLen = 0;
    if (!rn::identityDecrypt(rnsId_.identityHash, rnsId_.x25519Priv, pv.data, pv.dataLen,
                             rnsDecScratch_, sizeof(rnsDecScratch_), decLen)) {
      return;
    }
    if (decLen <= rn::kTruncHashLen + rn::kSigLen) return;
    const ReticulumPeerInfo* senderRp = findRnsPeerByDestHash(rnsDecScratch_);
    rn::LxmfParsed lx{};
    if (!rn::parseLxmfPlaintext(rnsId_.lxmfDestHash, rnsDecScratch_, decLen, false,
                                senderRp ? senderRp->ed25519Pub : nullptr, lx)) {
      return;
    }
    if (lx.signatureChecked && !lx.signatureValid) return;

    const size_t prfLen = rn::buildSinglePacketProof(rnsId_, pv.packetHash, rnsScratch_,
                                                     sizeof(rnsScratch_), true);
    if (prfLen > 0U) {
      sendReplyRaw(rnsScratch_, prfLen);
    }
    deliverIncomingLxmf(lx, rssiDbm, snrDb, pv.hops, fromTcp);
    return;
  }

  // 6. DATA over an active incoming Reticulum Link (DIRECT LXMF from Columba / Sideband)
  if (pv.packetType == rn::kPktData && pv.destType == rn::kDestLink) {
    for (size_t i = 0; i < kMaxRnsLinks; ++i) {
      auto& slot = rnsLinks_[i];
      if (!slot.active || std::memcmp(slot.linkId, pv.destHash, rn::kTruncHashLen) != 0) continue;
      slot.lastActiveMs = millis();
      if (pv.context == rn::kCtxLinkClose) {
        slot.active = false;
        return;
      }
      if (pv.context == rn::kCtxKeepalive) {
        // Per RNS/Link.py:1252-1257, responder echoes 0xFE when initiator sends 0xFF keepalive
        if (pv.dataLen == 1U && pv.data[0] == rn::kKeepalivePing) {
          const size_t kaLen =
              rn::buildLinkKeepaliveEcho(slot.linkId, rnsScratch_, sizeof(rnsScratch_));
          if (kaLen > 0U) {
            sendReplyRaw(rnsScratch_, kaLen);
          }
        }
        return;
      }
      if (pv.context == rn::kCtxLrRtt) {
        return;
      }
      if (pv.context != rn::kCtxNone) return;

      size_t decLen = 0;
      if (!rn::tokenDecrypt(slot.derivedKey, slot.derivedKeyLen, pv.data, pv.dataLen,
                            rnsDecScratch_, sizeof(rnsDecScratch_), decLen)) {
        return;
      }
      if (decLen <= 2 * rn::kTruncHashLen + rn::kSigLen) return;
      const ReticulumPeerInfo* senderRp = findRnsPeerByDestHash(rnsDecScratch_ + rn::kTruncHashLen);
      rn::LxmfParsed lx{};
      if (!rn::parseLxmfPlaintext(rnsId_.lxmfDestHash, rnsDecScratch_, decLen, true,
                                  senderRp ? senderRp->ed25519Pub : nullptr, lx)) {
        return;
      }
      if (lx.signatureChecked && !lx.signatureValid) return;

      const size_t prfLen = rn::buildLinkPacketProof(rnsId_, slot.linkId, pv.packetHash,
                                                     rnsScratch_, sizeof(rnsScratch_));
      if (prfLen > 0U) {
        sendReplyRaw(rnsScratch_, prfLen);
      }
      deliverIncomingLxmf(lx, rssiDbm, snrDb, pv.hops, fromTcp);
      return;
    }
    // 6b. Validated relayed Link packet (LoRa <-> TCP Gateway OR LoRa <-> LoRa Relay)
    if (canGateway || canLoRaRelay) {
      ReticulumLinkRelayEntry* lr = findRnsLinkRelay(pv.destHash);
      if (lr != nullptr && lr->validated) {
        const bool targetTcp = (lr->fromTcp == lr->toTcp) ? lr->toTcp : !fromTcp;
        const size_t fwdLen =
            rn::buildIncrementedHopPacket(raw, len, rnsH2Scratch_, sizeof(rnsH2Scratch_));
        if (fwdLen > 0U) {
          bool sent = false;
          if (targetTcp && canGateway) {
            sent = sendGatewayToTcp(rnsH2Scratch_, fwdLen);
          } else if (!targetTcp && fromTcp && canGateway) {
            sent = sendGatewayToLoRa(rnsH2Scratch_, fwdLen);
          } else if (!targetTcp && !fromTcp && canLoRaRelay) {
            sent = enqueueRnsTx(rnsH2Scratch_, fwdLen, 0U);
          }
          if (sent) {
            lr->lastActivityMs = millis();
            if (pv.context == rn::kCtxLinkClose) {
              lr->active = false;
            }
          }
        }
      }
    }
    return;
  }

  // 7. PROOF -> LRPROOF link-relay validation, local Delivery Proof, or reverse-table relay
  if (pv.packetType == rn::kPktProof) {
    if (pv.context == rn::kCtxLrProof && (canGateway || canLoRaRelay)) {
      ReticulumLinkRelayEntry* lr = findRnsLinkRelay(pv.destHash);
      if (lr != nullptr && lr->toTcp == fromTcp) {
        const size_t fwdLen =
            rn::buildIncrementedHopPacket(raw, len, rnsH2Scratch_, sizeof(rnsH2Scratch_));
        if (fwdLen > 0U) {
          bool sent = false;
          if (lr->fromTcp && canGateway) {
            sent = sendGatewayToTcp(rnsH2Scratch_, fwdLen);
          } else if (!lr->fromTcp && fromTcp && canGateway) {
            sent = sendGatewayToLoRa(rnsH2Scratch_, fwdLen);
          } else if (!lr->fromTcp && !fromTcp && canLoRaRelay) {
            sent = enqueueRnsTx(rnsH2Scratch_, fwdLen, 0U);
          }
          if (sent) {
            lr->validated = true;
            lr->lastActivityMs = millis();
            Serial.printf("[RNS %s] Validated & relayed LRPROOF %s->%s\n",
                          (lr->fromTcp != lr->toTcp) ? "GW" : "RELAY",
                          fromTcp ? "TCP" : "LoRa", lr->fromTcp ? "TCP" : "LoRa");
          }
        }
        return;
      }
    }
    // Check if this is a link-layer DATA PROOF for an active relayed Link
    if (pv.destType == rn::kDestLink && (canGateway || canLoRaRelay)) {
      ReticulumLinkRelayEntry* lr = findRnsLinkRelay(pv.destHash);
      if (lr != nullptr && lr->validated) {
        const bool targetTcp = (lr->fromTcp == lr->toTcp) ? lr->toTcp : !fromTcp;
        const size_t fwdLen =
            rn::buildIncrementedHopPacket(raw, len, rnsH2Scratch_, sizeof(rnsH2Scratch_));
        if (fwdLen > 0U) {
          if (targetTcp && canGateway) {
            sendGatewayToTcp(rnsH2Scratch_, fwdLen);
          } else if (!targetTcp && fromTcp && canGateway) {
            sendGatewayToLoRa(rnsH2Scratch_, fwdLen);
          } else if (!targetTcp && !fromTcp && canLoRaRelay) {
            enqueueRnsTx(rnsH2Scratch_, fwdLen, 0U);
          }
        }
        return;
      }
    }
    for (size_t i = 0; i < kPendingRnsProofCap; ++i) {
      auto& e = pendingRnsProofs_[i];
      if (!e.active) continue;
      const ReticulumPeerInfo* rp = findRnsPeerByNodeId(e.peerNodeId);
      if (rp == nullptr) continue;
      if (rn::verifyPacketProof(rp->ed25519Pub, e.packetHash, pv)) {
        e.active = false;
        for (size_t m = 0; m < msgCount_; ++m) {
          const size_t idx = (msgHead_ + kMaxMessages - msgCount_ + m) % kMaxMessages;
          if (messages_[idx].seqId == e.msgSeqId) {
            messages_[idx].delivered = true;
            messages_[idx].failed = false;
            dirtyMessages_ = true;
            ++revision_;
            Serial.printf("[RNS PROOF %s] Delivery confirmed for seq=%lu\n",
                          fromTcp ? "TCP" : "LORA", static_cast<unsigned long>(e.msgSeqId));
            break;
          }
        }
        return;
      }
    }
    bool returnViaTcp = false;
    if ((canLoRaRelay || canGateway) && consumeRnsReverse(pv.destHash, returnViaTcp)) {
      const size_t fwdLen =
          rn::buildIncrementedHopPacket(raw, len, rnsH2Scratch_, sizeof(rnsH2Scratch_));
      if (fwdLen > 0U) {
        if (returnViaTcp && !fromTcp && canGateway) {
          if (sendGatewayToTcp(rnsH2Scratch_, fwdLen)) {
            Serial.println("[RNS GW LoRa->TCP] Forwarded Delivery Proof back to TCP sender");
          }
        } else if (!returnViaTcp && fromTcp && canGateway) {
          if (sendGatewayToLoRa(rnsH2Scratch_, fwdLen)) {
            Serial.println("[RNS GW TCP->LoRa] Forwarded Delivery Proof back to LoRa sender");
          }
        } else if (!returnViaTcp && !fromTcp && canLoRaRelay) {
          if (enqueueRnsTx(rnsH2Scratch_, fwdLen, 0U)) {
            ++repeaterStats_.relayedDirect;
            Serial.println("[RNS RELAY] Forwarded Delivery Proof back across LoRa hop");
          }
        }
      }
    }
  }
}

}  // namespace lily::mesh
