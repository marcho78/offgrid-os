#include "lily/mesh/secure_note_service.hpp"

#include <Arduino.h>
#include <LittleFS.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <esp_system.h>
#include "lily/core/meshcore_codec.hpp"
#include "lily/core/meshtastic_codec.hpp"

namespace lily::mesh {

namespace {

constexpr const char* kVaultPath = "/secnotes.bin";
constexpr uint32_t kVaultFileMagic = 0x4F475356U;  // 'OGSV'
constexpr uint16_t kVaultFileVersion = 1U;
constexpr uint32_t kChunkPaceMs = 1100U;
constexpr uint32_t kRetryWaitMs = 3800U;
constexpr uint8_t kMaxRetryRounds = 2U;
constexpr uint32_t kReassemblyTimeoutMs = 90000U;

struct VaultFileHeader {
  uint32_t magic = kVaultFileMagic;
  uint16_t version = kVaultFileVersion;
  uint16_t count = 0;
};

struct PersistedVaultMeta {
  uint8_t outgoing = 0;
  uint8_t unread = 0;
  uint8_t openedOnce = 0;
  uint8_t flags = 0;
  uint8_t transport = 0;
  uint8_t txState = 0;
  uint8_t totalChunks = 0;
  uint8_t ackedChunks = 0;
  uint32_t noteId = 0;
  uint32_t createdEpochSec = 0;
  uint32_t ttlSec = 0;
  uint32_t peerNodeId = 0;
  float rssiDbm = 0.0f;
  float snrDb = 0.0f;
  uint8_t hops = 0;
  uint8_t pad = 0;
  uint16_t blobLen = 0;
  char peerLabel[28]{};
};

template <size_t N>
void copySafe(char (&dst)[N], const char* src) {
  if (src == nullptr) {
    dst[0] = '\0';
    return;
  }
  snprintf(dst, N, "%s", src);
}

}  // namespace

uint8_t SecureNoteService::popcount16(uint16_t mask) {
  uint8_t n = 0;
  while (mask != 0) {
    n = static_cast<uint8_t>(n + (mask & 1U));
    mask >>= 1U;
  }
  return n;
}

core::Error SecureNoteService::init(bsp::Bsp& bsp, radio::RadioService& radio, MeshService& mesh) {
  if (initialized_) return core::Error::Ok;
  bsp_ = &bsp;
  radio_ = &radio;
  mesh_ = &mesh;
  loadFromFs();
  initialized_ = true;
  ++revision_;
  return core::Error::Ok;
}

SecureTransport SecureNoteService::activeTransport() const {
  if (radio_ == nullptr) return SecureTransport::MeshCore;
  switch (radio_->config().profile) {
    case core::RadioProfile::Meshtastic:
      return SecureTransport::Meshtastic;
    case core::RadioProfile::MeshCore:
      return SecureTransport::MeshCore;
    case core::RadioProfile::RawLoRa:
      return SecureTransport::RawLoRa;
  }
  return SecureTransport::MeshCore;
}

uint32_t SecureNoteService::currentEpochSec() const {
  const time_t nowT = std::time(nullptr);
  if (nowT >= 1700000000L) {
    return static_cast<uint32_t>(nowT);
  }
  return millis() / 1000U;
}

uint32_t SecureNoteService::remainingTtlSec(const SecureVaultEntry& e, uint32_t nowMs) const {
  if (!e.used || e.ttlSec == 0) return 0U;
  const uint32_t elapsedSec = (nowMs - e.createdAtMs) / 1000U;
  if (elapsedSec >= e.ttlSec) return 0U;
  return e.ttlSec - elapsedSec;
}

void SecureNoteService::wipeEntry(SecureVaultEntry& e) {
  core::secnote::secureZero(&e, sizeof(e));
}

SecureVaultEntry* SecureNoteService::findMut(uint32_t noteId) {
  for (size_t i = 0; i < kMaxNotes; ++i) {
    if (vault_[i].used && vault_[i].noteId == noteId) return &vault_[i];
  }
  return nullptr;
}

const SecureVaultEntry* SecureNoteService::findById(uint32_t noteId) const {
  for (size_t i = 0; i < kMaxNotes; ++i) {
    if (vault_[i].used && vault_[i].noteId == noteId) return &vault_[i];
  }
  return nullptr;
}

SecureVaultEntry* SecureNoteService::allocVaultSlot() {
  for (size_t i = 0; i < kMaxNotes; ++i) {
    if (!vault_[i].used) return &vault_[i];
  }
  // Evict oldest entry (preferring already-opened or outgoing notes over unread inbox notes)
  size_t victim = 0;
  bool foundNonUnread = false;
  for (size_t i = 0; i < kMaxNotes; ++i) {
    if (!vault_[i].unread) {
      if (!foundNonUnread ||
          static_cast<int32_t>(vault_[i].createdAtMs - vault_[victim].createdAtMs) < 0) {
        victim = i;
        foundNonUnread = true;
      }
    } else if (!foundNonUnread &&
               static_cast<int32_t>(vault_[i].createdAtMs - vault_[victim].createdAtMs) < 0) {
      victim = i;
    }
  }
  wipeEntry(vault_[victim]);
  return &vault_[victim];
}

size_t SecureNoteService::count() const {
  size_t n = 0;
  for (size_t i = 0; i < kMaxNotes; ++i) {
    if (vault_[i].used) ++n;
  }
  return n;
}

const SecureVaultEntry* SecureNoteService::entryAt(size_t visibleIdx) const {
  // Present newest-first order by createdAtMs
  size_t indices[kMaxNotes]{};
  size_t n = 0;
  for (size_t i = 0; i < kMaxNotes; ++i) {
    if (vault_[i].used) indices[n++] = i;
  }
  if (visibleIdx >= n) return nullptr;
  // Simple insertion sort (n <= 16)
  for (size_t i = 1; i < n; ++i) {
    const size_t key = indices[i];
    size_t j = i;
    while (j > 0 && static_cast<int32_t>(vault_[key].createdAtMs -
                                         vault_[indices[j - 1]].createdAtMs) > 0) {
      indices[j] = indices[j - 1];
      --j;
    }
    indices[j] = key;
  }
  return &vault_[indices[visibleIdx]];
}

uint16_t SecureNoteService::unreadCount() const {
  uint16_t n = 0;
  for (size_t i = 0; i < kMaxNotes; ++i) {
    if (vault_[i].used && !vault_[i].outgoing && vault_[i].unread) ++n;
  }
  return n;
}

SecureTxProgress SecureNoteService::txProgress() const {
  SecureTxProgress p{};
  p.active = tx_.active;
  p.noteId = tx_.noteId;
  p.transport = tx_.transport;
  p.totalChunks = tx_.totalChunks;
  p.sentChunks = tx_.sentCount;
  p.ackedChunks = popcount16(tx_.ackedMask);
  p.retryRound = tx_.retryRound;
  return p;
}

SecureRxProgress SecureNoteService::rxProgress() const {
  SecureRxProgress p{};
  for (size_t i = 0; i < kMaxReassembly; ++i) {
    if (rxSlots_[i].active) {
      p.active = true;
      p.noteId = rxSlots_[i].noteId;
      p.transport = rxSlots_[i].transport;
      p.totalChunks = rxSlots_[i].totalChunks;
      p.receivedChunks = popcount16(rxSlots_[i].rxMask);
      break;
    }
  }
  return p;
}

void SecureNoteService::sendWireFrame(SecureTransport transport,
                                      uint32_t toNode,
                                      const uint8_t* frame,
                                      size_t frameLen) {
  if (radio_ == nullptr || frame == nullptr || frameLen == 0) return;
  if (!radio_->metrics().enabled || radio_->metrics().listenOnly) return;

  size_t airLen = 0;
  if (transport == SecureTransport::RawLoRa) {
    if (frameLen > sizeof(airBuf_)) return;
    std::memcpy(airBuf_, frame, frameLen);
    airLen = frameLen;
  } else if (transport == SecureTransport::MeshCore) {
    airLen = core::meshcore::encodeGrpDataPacket(frame, frameLen, airBuf_, sizeof(airBuf_));
  } else if (transport == SecureTransport::Meshtastic && mesh_ != nullptr) {
    const core::MeshChannel* ch = mesh_->findChannelById(0U);
    if (ch == nullptr) {
      for (size_t i = 0; i < mesh_->channelCount(); ++i) {
        const auto* c = mesh_->channelAt(i);
        if (c != nullptr && c->protocol == core::MeshProtocol::Meshtastic) {
          ch = c;
          break;
        }
      }
    }
    if (ch == nullptr) return;
    const uint32_t dest = (toNode == 0U) ? core::meshtastic::kBroadcastAddr : toNode;
    airLen = core::meshtastic::encodePrivateAppPacket(mesh_->identity().meshtasticNodeId, dest,
                                                      mesh_->nextExternalPacketId(), *ch, frame,
                                                      frameLen, airBuf_, sizeof(airBuf_));
  }
  if (airLen > 0) {
    radio_->transmit(airBuf_, airLen);
  }
}

core::Error SecureNoteService::sendNote(const SecureSendRequest& req, uint32_t* outNoteId) {
  if (!initialized_ || bsp_ == nullptr || radio_ == nullptr || mesh_ == nullptr) {
    return core::Error::NotInitialized;
  }
  if (req.body == nullptr || req.body[0] == '\0') {
    return core::Error::InvalidArg;
  }
  if (req.transmitOverLora) {
    if (!radio_->metrics().enabled) return core::Error::HardwareFault;
    if (radio_->metrics().listenOnly) return core::Error::Unsupported;
    if (tx_.active) return core::Error::BusBusy;
  }

  uint8_t recipXPub[32]{};
  uint32_t toNode = core::meshtastic::kBroadcastAddr;
  char label[28]{};

  if (req.mode == core::secnote::KeyMode::PeerE2EE) {
    if (req.selfTest) {
      std::memcpy(recipXPub, mesh_->identity().x25519Pub, 32);
      toNode = mesh_->identity().meshtasticNodeId;
      copySafe(label, "Self (Vault)");
    } else if (req.explicitX25519Pub32 != nullptr) {
      std::memcpy(recipXPub, req.explicitX25519Pub32, 32);
      toNode = (req.peerNodeId != 0) ? req.peerNodeId : core::meshtastic::kBroadcastAddr;
      copySafe(label, (req.peerLabel && req.peerLabel[0]) ? req.peerLabel : "Direct Key");
    } else {
      const core::MeshPeer* peer = mesh_->findPeer(req.peerProtocol, req.peerNodeId);
      if (peer == nullptr) {
        // Fallback: search across both protocols by nodeId
        peer = mesh_->findPeer(core::MeshProtocol::MeshCore, req.peerNodeId);
        if (peer == nullptr) {
          peer = mesh_->findPeer(core::MeshProtocol::Meshtastic, req.peerNodeId);
        }
      }
      if (peer == nullptr || !peer->hasPubKey) {
        return core::Error::NotFound;
      }
      if (peer->protocol == core::MeshProtocol::MeshCore) {
        core::crypto::ed25519PubToX25519(recipXPub, peer->pubKey);
      } else {
        std::memcpy(recipXPub, peer->pubKey, 32);
        toNode = peer->nodeId;
      }
      copySafe(label, peer->longName[0] ? peer->longName : peer->shortName);
    }
  } else {
    if (req.passphrase == nullptr || req.passphrase[0] == '\0') {
      return core::Error::InvalidArg;
    }
    copySafe(label, "Sealed Drop");
  }

  uint8_t salt16[16]{};
  uint8_t ephPriv32[32]{};
  esp_fill_random(salt16, sizeof(salt16));
  esp_fill_random(ephPriv32, sizeof(ephPriv32));
  uint32_t noteId = esp_random();
  if (noteId == 0U) noteId = 0x06540001U;

  core::secnote::SealParams sp{};
  sp.mode = req.mode;
  sp.noteId = noteId;
  sp.ttlSec = req.ttlSec;
  sp.burnAfterRead = req.burnAfterRead;
  sp.signNote = true;
  sp.recipientX25519Pub32 = (req.mode == core::secnote::KeyMode::PeerE2EE) ? recipXPub : nullptr;
  sp.passphrase = req.passphrase;
  sp.senderEdSeed32 = mesh_->identity().ed25519Seed;
  sp.senderEdPub32 = mesh_->identity().ed25519Pub;
  sp.salt16 = salt16;
  sp.ephPriv32 = ephPriv32;
  sp.title = (req.title && req.title[0]) ? req.title : "Secure Note";
  sp.senderName = bsp_->settings().nodeName;
  sp.body = req.body;

  SecureVaultEntry* slot = allocVaultSlot();
  wipeEntry(*slot);
  const size_t blobLen =
      core::secnote::sealNoteWithScratch(sp, slot->blob, sizeof(slot->blob), codecScratch_);
  core::secnote::secureZero(salt16, sizeof(salt16));
  core::secnote::secureZero(ephPriv32, sizeof(ephPriv32));
  core::secnote::secureZero(recipXPub, sizeof(recipXPub));

  if (blobLen == 0) {
    wipeEntry(*slot);
    return core::Error::InvalidArg;
  }

  core::secnote::EnvelopeHeader hdr{};
  core::secnote::parseEnvelopeHeader(slot->blob, blobLen, hdr);
  const uint8_t nChunks = core::secnote::computeChunkCount(blobLen);
  const SecureTransport tr = req.transmitOverLora ? activeTransport() : SecureTransport::AirGap;

  slot->used = true;
  slot->outgoing = !req.selfTest;
  slot->unread = req.selfTest;
  slot->openedOnce = false;
  slot->noteId = noteId;
  slot->createdAtMs = millis();
  slot->createdEpochSec = currentEpochSec();
  slot->ttlSec = req.ttlSec;
  slot->flags = hdr.flags;
  slot->transport = tr;
  slot->txState = req.transmitOverLora ? SecureTxState::Sending : SecureTxState::Sent;
  slot->totalChunks = nChunks;
  slot->ackedChunks = 0;
  slot->peerNodeId = req.peerNodeId;
  copySafe(slot->peerLabel, label);
  slot->blobLen = static_cast<uint16_t>(blobLen);

  if (req.transmitOverLora && nChunks > 0) {
    tx_ = ActiveTx{};
    tx_.active = true;
    tx_.noteId = noteId;
    tx_.toNode = toNode;
    tx_.transport = tr;
    tx_.totalChunks = nChunks;
    tx_.nextChunkIdx = 0;
    tx_.sentCount = 0;
    tx_.retryRound = 0;
    tx_.ackedMask = 0;
    tx_.expectAck = (req.mode == core::secnote::KeyMode::PeerE2EE && !req.selfTest);
    tx_.awaitingTxDone = false;
    tx_.nextSendMs = millis() + 20U;
    tx_.blobLen = static_cast<uint16_t>(blobLen);
    std::memcpy(tx_.blob, slot->blob, blobLen);
  }

  dirtyFs_ = true;
  ++revision_;
  Serial.printf("[SECNOTE TX] id=%08lx mode=%s tr=%s chunks=%u bytes=%u burn=%d ttl=%lu\n",
                static_cast<unsigned long>(noteId),
                (req.mode == core::secnote::KeyMode::SealedDrop) ? "drop" : "e2ee",
                secureTransportTag(tr), static_cast<unsigned>(nChunks),
                static_cast<unsigned>(blobLen), req.burnAfterRead ? 1 : 0,
                static_cast<unsigned long>(req.ttlSec));
  if (outNoteId != nullptr) *outNoteId = noteId;
  return core::Error::Ok;
}

core::Error SecureNoteService::importArmoredNote(const char* armoredText, uint32_t* outNoteId) {
  if (!initialized_ || armoredText == nullptr || armoredText[0] == '\0') {
    return core::Error::InvalidArg;
  }
  const size_t len =
      core::secnote::decodeArmoredBlob(armoredText, importBuf_, sizeof(importBuf_));
  if (len == 0) {
    core::secnote::secureZero(importBuf_, sizeof(importBuf_));
    return core::Error::InvalidArg;
  }
  core::secnote::EnvelopeHeader hdr{};
  if (!core::secnote::parseEnvelopeHeader(importBuf_, len, hdr)) {
    core::secnote::secureZero(importBuf_, sizeof(importBuf_));
    return core::Error::InvalidArg;
  }

  SecureVaultEntry* slot = findMut(hdr.noteId);
  if (slot == nullptr) slot = allocVaultSlot();
  wipeEntry(*slot);
  slot->used = true;
  slot->outgoing = false;
  slot->unread = true;
  slot->noteId = hdr.noteId;
  slot->createdAtMs = millis();
  slot->createdEpochSec = currentEpochSec();
  slot->ttlSec = hdr.ttlSec;
  slot->flags = hdr.flags;
  slot->transport = SecureTransport::AirGap;
  slot->txState = SecureTxState::None;
  slot->totalChunks = core::secnote::computeChunkCount(len);
  slot->ackedChunks = slot->totalChunks;
  copySafe(slot->peerLabel, hdr.isSealedDrop() ? "Imported Drop" : "Imported E2EE");
  slot->blobLen = static_cast<uint16_t>(len);
  std::memcpy(slot->blob, importBuf_, len);
  core::secnote::secureZero(importBuf_, sizeof(importBuf_));

  dirtyFs_ = true;
  ++revision_;
  if (outNoteId != nullptr) *outNoteId = hdr.noteId;
  if (incomingCb_ != nullptr) {
    incomingCb_(*slot, incomingCtx_);
  }
  return core::Error::Ok;
}

core::Error SecureNoteService::openNote(uint32_t noteId,
                                        const char* passphrase,
                                        core::secnote::OpenedNote& out,
                                        bool burnImmediately) {
  core::secnote::secureZero(&out, sizeof(out));
  if (!initialized_ || mesh_ == nullptr) return core::Error::NotInitialized;

  purgeExpired(millis());
  SecureVaultEntry* e = findMut(noteId);
  if (e == nullptr) return core::Error::NotFound;

  const bool ok = core::secnote::openNoteWithScratch(
      e->blob, e->blobLen, mesh_->identity().x25519Priv, mesh_->identity().ed25519Scalar,
      passphrase, out, codecScratch_);
  if (!ok) {
    return core::Error::InvalidArg;
  }

  e->unread = false;
  e->openedOnce = true;
  if (burnImmediately && e->isBurnAfterRead()) {
    wipeEntry(*e);
  }
  dirtyFs_ = true;
  ++revision_;
  return core::Error::Ok;
}

core::Error SecureNoteService::burnNote(uint32_t noteId) {
  if (!initialized_) return core::Error::NotInitialized;
  SecureVaultEntry* e = findMut(noteId);
  if (e == nullptr) return core::Error::NotFound;

  if (tx_.active && tx_.noteId == noteId) {
    core::secnote::secureZero(&tx_, sizeof(tx_));
  }
  wipeEntry(*e);
  clearOpenScratch();
  dirtyFs_ = true;
  ++revision_;
  saveToFs();  // Persist wipe immediately so burned notes never survive reboot
  return core::Error::Ok;
}

size_t SecureNoteService::exportArmored(uint32_t noteId, char* out, size_t outCap) const {
  const SecureVaultEntry* e = findById(noteId);
  if (e == nullptr || e->blobLen == 0) return 0;
  return core::secnote::encodeArmoredBlob(e->blob, e->blobLen, out, outCap);
}

void SecureNoteService::handleWireFrame(SecureTransport transport,
                                        uint32_t fromNode,
                                        const uint8_t* data,
                                        size_t len,
                                        float rssiDbm,
                                        float snrDb,
                                        uint8_t hops) {
  if (!initialized_ || !core::secnote::isSecureNoteWireFrame(data, len)) return;

  core::secnote::ChunkView cv{};
  if (!core::secnote::decodeChunkOrAckFrame(data, len, cv)) return;

  // --- Selective ACK ("OGSA") ---
  if (cv.isAck) {
    if (tx_.active && tx_.noteId == cv.noteId) {
      tx_.ackedMask |= cv.ackBitmask;
      SecureVaultEntry* ve = findMut(cv.noteId);
      if (ve != nullptr) {
        ve->ackedChunks = popcount16(tx_.ackedMask);
      }
      const uint16_t want = core::secnote::fullChunkMask(tx_.totalChunks);
      if ((tx_.ackedMask & want) == want) {
        if (ve != nullptr) {
          ve->txState = SecureTxState::Delivered;
          ve->ackedChunks = tx_.totalChunks;
        }
        core::secnote::secureZero(&tx_, sizeof(tx_));
        dirtyFs_ = true;
        Serial.printf("[SECNOTE ACK] id=%08lx DELIVERED (all %u chunks)\n",
                      static_cast<unsigned long>(cv.noteId), static_cast<unsigned>(cv.totalChunks));
      }
      ++revision_;
    } else if (SecureVaultEntry* ve = findMut(cv.noteId)) {
      const uint16_t want = core::secnote::fullChunkMask(ve->totalChunks);
      if (ve->outgoing && (cv.ackBitmask & want) == want &&
          ve->txState != SecureTxState::Delivered) {
        ve->txState = SecureTxState::Delivered;
        ve->ackedChunks = ve->totalChunks;
        dirtyFs_ = true;
        ++revision_;
      }
    }
    return;
  }

  // --- Data Chunk ("OGSC") ---
  // Ignore our own echoes for notes we already have in vault
  if (findById(cv.noteId) != nullptr) {
    // Still reply with full ACK if sender didn't hear our previous ACK
    const SecureVaultEntry* existing = findById(cv.noteId);
    if (existing != nullptr && !existing->outgoing && (cv.flags & core::secnote::kChunkFlagWantAck) &&
        radio_ != nullptr && !radio_->metrics().listenOnly) {
      pendingAck_.active = true;
      pendingAck_.sendAtMs = millis() + 260U;
      pendingAck_.noteId = cv.noteId;
      pendingAck_.toNode = fromNode;
      pendingAck_.totalChunks = cv.totalChunks;
      pendingAck_.rxMask = core::secnote::fullChunkMask(cv.totalChunks);
      pendingAck_.transport = transport;
    }
    return;
  }

  // Find or allocate reassembly slot
  ReassemblySlot* slot = nullptr;
  for (size_t i = 0; i < kMaxReassembly; ++i) {
    if (rxSlots_[i].active && rxSlots_[i].noteId == cv.noteId) {
      slot = &rxSlots_[i];
      break;
    }
  }
  if (slot == nullptr) {
    size_t pick = 0;
    for (size_t i = 0; i < kMaxReassembly; ++i) {
      if (!rxSlots_[i].active) {
        pick = i;
        break;
      }
      if (static_cast<int32_t>(rxSlots_[i].lastChunkMs - rxSlots_[pick].lastChunkMs) < 0) {
        pick = i;
      }
    }
    slot = &rxSlots_[pick];
    core::secnote::secureZero(slot, sizeof(*slot));
    slot->active = true;
    slot->noteId = cv.noteId;
    slot->totalChunks = cv.totalChunks;
    slot->firstSeenMs = millis();
    slot->transport = transport;
    slot->fromNode = fromNode;
  }

  if (slot->totalChunks != cv.totalChunks) return;
  const size_t off = static_cast<size_t>(cv.chunkIdx) * core::secnote::kChunkDataMax;
  if (off + cv.dataLen > sizeof(slot->buf)) return;

  std::memcpy(slot->buf + off, cv.data, cv.dataLen);
  if (off + cv.dataLen > slot->totalBytes) {
    slot->totalBytes = static_cast<uint16_t>(off + cv.dataLen);
  }
  slot->rxMask |= static_cast<uint16_t>(1U << cv.chunkIdx);
  slot->lastChunkMs = millis();
  slot->rssiDbm = rssiDbm;
  slot->snrDb = snrDb;
  slot->hops = hops;
  slot->wantAck = slot->wantAck || ((cv.flags & core::secnote::kChunkFlagWantAck) != 0);
  ++revision_;

  const uint16_t fullMask = core::secnote::fullChunkMask(slot->totalChunks);
  Serial.printf("[SECNOTE RX] id=%08lx chunk=%u/%u tr=%s rssi=%.0f\n",
                static_cast<unsigned long>(cv.noteId), static_cast<unsigned>(cv.chunkIdx + 1),
                static_cast<unsigned>(cv.totalChunks), secureTransportTag(transport),
                static_cast<double>(rssiDbm));

  // If complete OR last chunk received with missing pieces, schedule selective ACK
  if ((slot->rxMask & fullMask) != fullMask) {
    if (cv.chunkIdx + 1U == cv.totalChunks && slot->wantAck && radio_ != nullptr &&
        !radio_->metrics().listenOnly) {
      pendingAck_.active = true;
      pendingAck_.sendAtMs = millis() + 300U;
      pendingAck_.noteId = slot->noteId;
      pendingAck_.toNode = slot->fromNode;
      pendingAck_.totalChunks = slot->totalChunks;
      pendingAck_.rxMask = slot->rxMask;
      pendingAck_.transport = slot->transport;
    }
    return;
  }

  // All chunks received! Validate envelope header before storing in vault
  core::secnote::EnvelopeHeader hdr{};
  if (!core::secnote::parseEnvelopeHeader(slot->buf, slot->totalBytes, hdr) ||
      hdr.noteId != slot->noteId) {
    core::secnote::secureZero(slot, sizeof(*slot));
    return;
  }

  // For PeerE2EE notes without passphrase, check if this note is actually addressed to us
  // before storing (passphrase-protected PeerE2EE and SealedDrops are stored for user unlock).
  if (!hdr.isSealedDrop() && !hdr.needsPassphrase() && mesh_ != nullptr) {
    const bool mine = core::secnote::openNoteWithScratch(
        slot->buf, slot->totalBytes, mesh_->identity().x25519Priv, mesh_->identity().ed25519Scalar,
        nullptr, openScratch_, codecScratch_);
    clearOpenScratch();
    if (!mine) {
      // Encrypted for a different recipient on the mesh — silently drop!
      core::secnote::secureZero(slot, sizeof(*slot));
      return;
    }
  }

  SecureVaultEntry* dst = allocVaultSlot();
  wipeEntry(*dst);
  dst->used = true;
  dst->outgoing = false;
  dst->unread = true;
  dst->noteId = hdr.noteId;
  dst->createdAtMs = millis();
  dst->createdEpochSec = currentEpochSec();
  dst->ttlSec = hdr.ttlSec;
  dst->flags = hdr.flags;
  dst->transport = slot->transport;
  dst->txState = SecureTxState::None;
  dst->totalChunks = slot->totalChunks;
  dst->ackedChunks = slot->totalChunks;
  dst->rssiDbm = slot->rssiDbm;
  dst->snrDb = slot->snrDb;
  dst->hops = slot->hops;
  dst->peerNodeId = slot->fromNode;
  copySafe(dst->peerLabel, hdr.isSealedDrop() ? "Sealed Drop" : "Encrypted Note");
  dst->blobLen = slot->totalBytes;
  std::memcpy(dst->blob, slot->buf, slot->totalBytes);

  if (slot->wantAck && radio_ != nullptr && !radio_->metrics().listenOnly) {
    pendingAck_.active = true;
    pendingAck_.sendAtMs = millis() + 260U;
    pendingAck_.noteId = slot->noteId;
    pendingAck_.toNode = slot->fromNode;
    pendingAck_.totalChunks = slot->totalChunks;
    pendingAck_.rxMask = fullMask;
    pendingAck_.transport = slot->transport;
  }

  core::secnote::secureZero(slot, sizeof(*slot));
  dirtyFs_ = true;
  ++revision_;

  Serial.printf("[SECNOTE IN] id=%08lx complete (%u B, %s, burn=%d, pin=%d)\n",
                static_cast<unsigned long>(dst->noteId), static_cast<unsigned>(dst->blobLen),
                secureTransportTag(dst->transport), dst->isBurnAfterRead() ? 1 : 0,
                dst->needsPassphrase() ? 1 : 0);

  if (incomingCb_ != nullptr) {
    incomingCb_(*dst, incomingCtx_);
  }
}

void SecureNoteService::handleTxDone(uint32_t airtimeMs, bool ok) {
  if (!tx_.active || !tx_.awaitingTxDone) return;
  tx_.awaitingTxDone = false;
  // Pace next chunk nicely after actual RF airtime so repeaters can breathe
  const uint32_t backoff = (airtimeMs * 2U) + 450U;
  const uint32_t delayMs = (backoff > kChunkPaceMs) ? backoff : kChunkPaceMs;
  tx_.nextSendMs = millis() + (ok ? delayMs : 1500U);
}

void SecureNoteService::purgeExpired(uint32_t nowMs) {
  bool removed = false;
  for (size_t i = 0; i < kMaxNotes; ++i) {
    if (vault_[i].used && vault_[i].ttlSec > 0) {
      const uint32_t elapsedSec = (nowMs - vault_[i].createdAtMs) / 1000U;
      if (elapsedSec >= vault_[i].ttlSec) {
        wipeEntry(vault_[i]);
        removed = true;
      }
    }
  }
  for (size_t i = 0; i < kMaxReassembly; ++i) {
    if (rxSlots_[i].active && (nowMs - rxSlots_[i].lastChunkMs) >= kReassemblyTimeoutMs) {
      core::secnote::secureZero(&rxSlots_[i], sizeof(rxSlots_[i]));
      ++revision_;
    }
  }
  if (removed) {
    dirtyFs_ = true;
    ++revision_;
  }
}

void SecureNoteService::tick(uint32_t nowMs) {
  if (!initialized_) return;

  // 1. Periodic TTL & stale reassembly cleanup (every 1s)
  if ((nowMs - lastReapMs_) >= 1000U) {
    lastReapMs_ = nowMs;
    purgeExpired(nowMs);
  }

  // 2. Send pending selective ACK
  if (pendingAck_.active && static_cast<int32_t>(nowMs - pendingAck_.sendAtMs) >= 0) {
    pendingAck_.active = false;
    const size_t n = core::secnote::encodeAckFrame(pendingAck_.noteId, pendingAck_.totalChunks,
                                                   pendingAck_.rxMask, chunkBuf_, sizeof(chunkBuf_));
    if (n > 0) {
      sendWireFrame(pendingAck_.transport, pendingAck_.toNode, chunkBuf_, n);
    }
  }

  // 3. Paced multi-chunk TX scheduler with selective retry
  if (tx_.active && !tx_.awaitingTxDone && static_cast<int32_t>(nowMs - tx_.nextSendMs) >= 0) {
    const uint16_t wantMask = core::secnote::fullChunkMask(tx_.totalChunks);
    // Advance nextChunkIdx past any already-acked chunks
    while (tx_.nextChunkIdx < tx_.totalChunks &&
           (tx_.ackedMask & static_cast<uint16_t>(1U << tx_.nextChunkIdx)) != 0U) {
      ++tx_.nextChunkIdx;
    }

    if (tx_.nextChunkIdx < tx_.totalChunks) {
      const size_t cLen = core::secnote::encodeChunkFrame(
          tx_.noteId, tx_.nextChunkIdx, tx_.totalChunks, tx_.expectAck, tx_.blob, tx_.blobLen,
          chunkBuf_, sizeof(chunkBuf_));
      if (cLen > 0) {
        sendWireFrame(tx_.transport, tx_.toNode, chunkBuf_, cLen);
        tx_.awaitingTxDone = true;
        tx_.nextSendMs = nowMs + 3500U;  // Fallback if radio TX callback doesn't fire
      }
      ++tx_.nextChunkIdx;
      if (tx_.sentCount < tx_.totalChunks) ++tx_.sentCount;
      ++revision_;
    } else if (tx_.expectAck && (tx_.ackedMask & wantMask) != wantMask &&
               tx_.retryRound < kMaxRetryRounds) {
      // Wait for selective ACK, then retransmit ONLY unacked chunks
      ++tx_.retryRound;
      tx_.nextChunkIdx = 0;
      tx_.nextSendMs = nowMs + kRetryWaitMs;
      ++revision_;
    } else {
      // Finished sending all chunks / retries
      SecureVaultEntry* ve = findMut(tx_.noteId);
      if (ve != nullptr && ve->txState == SecureTxState::Sending) {
        ve->txState = ((tx_.ackedMask & wantMask) == wantMask && tx_.expectAck)
                          ? SecureTxState::Delivered
                          : SecureTxState::Sent;
      }
      core::secnote::secureZero(&tx_, sizeof(tx_));
      dirtyFs_ = true;
      ++revision_;
    }
  }

  // 4. Lazy persistence (ONLY sealed ciphertext!)
  if (dirtyFs_ && (nowMs - lastSaveMs_) >= 2000U) {
    saveToFs();
  }
}

void SecureNoteService::flushPersistence() {
  if (dirtyFs_) {
    saveToFs();
  }
}

void SecureNoteService::loadFromFs() {
  if (!LittleFS.exists(kVaultPath)) return;
  File f = LittleFS.open(kVaultPath, FILE_READ);
  if (!f) return;

  VaultFileHeader hdr{};
  if (f.read(reinterpret_cast<uint8_t*>(&hdr), sizeof(hdr)) != sizeof(hdr) ||
      hdr.magic != kVaultFileMagic || hdr.version != kVaultFileVersion) {
    f.close();
    return;
  }

  const size_t n = (hdr.count > kMaxNotes) ? kMaxNotes : hdr.count;
  const uint32_t nowMs = millis();
  for (size_t i = 0; i < n; ++i) {
    PersistedVaultMeta m{};
    if (f.read(reinterpret_cast<uint8_t*>(&m), sizeof(m)) != sizeof(m)) break;
    if (m.blobLen == 0 || m.blobLen > core::secnote::kMaxEnvelopeBytes) break;

    SecureVaultEntry& e = vault_[i];
    wipeEntry(e);
    if (f.read(e.blob, m.blobLen) != m.blobLen) {
      wipeEntry(e);
      break;
    }
    core::secnote::EnvelopeHeader eh{};
    if (!core::secnote::parseEnvelopeHeader(e.blob, m.blobLen, eh)) {
      wipeEntry(e);
      continue;
    }

    e.used = true;
    e.outgoing = (m.outgoing != 0);
    e.unread = (m.unread != 0);
    e.openedOnce = (m.openedOnce != 0);
    e.flags = eh.flags;
    e.transport = static_cast<SecureTransport>(m.transport <= 3 ? m.transport : 1);
    e.txState = static_cast<SecureTxState>(m.txState <= 4 ? m.txState : 2);
    if (e.txState == SecureTxState::Sending) e.txState = SecureTxState::Sent;
    e.totalChunks = m.totalChunks;
    e.ackedChunks = m.ackedChunks;
    e.noteId = eh.noteId;
    e.createdAtMs = nowMs;
    e.createdEpochSec = m.createdEpochSec;
    e.ttlSec = eh.ttlSec;
    e.peerNodeId = m.peerNodeId;
    e.rssiDbm = m.rssiDbm;
    e.snrDb = m.snrDb;
    e.hops = m.hops;
    e.blobLen = m.blobLen;
    copySafe(e.peerLabel, m.peerLabel);
  }
  f.close();
}

void SecureNoteService::saveToFs() {
  dirtyFs_ = false;
  lastSaveMs_ = millis();

  File f = LittleFS.open(kVaultPath, FILE_WRITE);
  if (!f) return;

  VaultFileHeader hdr{};
  hdr.count = static_cast<uint16_t>(count());
  f.write(reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr));

  for (size_t i = 0; i < kMaxNotes; ++i) {
    const auto& e = vault_[i];
    if (!e.used || e.blobLen == 0) continue;
    PersistedVaultMeta m{};
    m.outgoing = e.outgoing ? 1U : 0U;
    m.unread = e.unread ? 1U : 0U;
    m.openedOnce = e.openedOnce ? 1U : 0U;
    m.flags = e.flags;
    m.transport = static_cast<uint8_t>(e.transport);
    m.txState = static_cast<uint8_t>(e.txState);
    m.totalChunks = e.totalChunks;
    m.ackedChunks = e.ackedChunks;
    m.noteId = e.noteId;
    m.createdEpochSec = e.createdEpochSec;
    m.ttlSec = e.ttlSec;
    m.peerNodeId = e.peerNodeId;
    m.rssiDbm = e.rssiDbm;
    m.snrDb = e.snrDb;
    m.hops = e.hops;
    m.blobLen = e.blobLen;
    copySafe(m.peerLabel, e.peerLabel);
    f.write(reinterpret_cast<const uint8_t*>(&m), sizeof(m));
    f.write(e.blob, e.blobLen);
  }
  f.close();
}

}  // namespace lily::mesh
