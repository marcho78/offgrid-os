#pragma once

#include <cstddef>
#include <cstdint>
#include "lily/bsp/bsp.hpp"
#include "lily/core/result.hpp"
#include "lily/core/secure_note_codec.hpp"
#include "lily/mesh/mesh_service.hpp"
#include "lily/radio/radio_service.hpp"

namespace lily::mesh {

enum class SecureTransport : uint8_t {
  Meshtastic = 0,
  MeshCore = 1,
  RawLoRa = 2,
  AirGap = 3,
};

inline const char* secureTransportName(SecureTransport t) {
  switch (t) {
    case SecureTransport::Meshtastic:
      return "Meshtastic";
    case SecureTransport::MeshCore:
      return "MeshCore";
    case SecureTransport::RawLoRa:
      return "Raw LoRa";
    case SecureTransport::AirGap:
      return "Air-Gap";
  }
  return "LoRa";
}

inline const char* secureTransportTag(SecureTransport t) {
  switch (t) {
    case SecureTransport::Meshtastic:
      return "MT";
    case SecureTransport::MeshCore:
      return "MC";
    case SecureTransport::RawLoRa:
      return "RAW";
    case SecureTransport::AirGap:
      return "DROP";
  }
  return "RF";
}

enum class SecureTxState : uint8_t {
  None = 0,
  Sending = 1,
  Sent = 2,
  Delivered = 3,
  Failed = 4,
};

struct SecureVaultEntry {
  bool used = false;
  bool outgoing = false;
  bool unread = false;
  bool openedOnce = false;
  uint32_t noteId = 0;
  uint32_t createdAtMs = 0;
  uint32_t createdEpochSec = 0;
  uint32_t ttlSec = 0;  // 0 = never expires
  uint8_t flags = 0;    // core::secnote::kFlag*
  SecureTransport transport = SecureTransport::MeshCore;
  SecureTxState txState = SecureTxState::None;
  uint8_t totalChunks = 0;
  uint8_t ackedChunks = 0;
  float rssiDbm = 0.0f;
  float snrDb = 0.0f;
  uint8_t hops = 0;
  uint32_t peerNodeId = 0;
  char peerLabel[28]{};  // Recipient name (outgoing) or source hint — NEVER locked plaintext
  uint16_t blobLen = 0;
  uint8_t blob[core::secnote::kMaxEnvelopeBytes]{};

  bool isSealedDrop() const { return (flags & core::secnote::kFlagSealedDrop) != 0; }
  bool needsPassphrase() const { return (flags & core::secnote::kFlagPassphrase) != 0; }
  bool isBurnAfterRead() const { return (flags & core::secnote::kFlagBurnAfterRead) != 0; }
  bool isSigned() const { return (flags & core::secnote::kFlagSigned) != 0; }
};

struct SecureSendRequest {
  core::secnote::KeyMode mode = core::secnote::KeyMode::PeerE2EE;
  bool selfTest = false;  // Encrypt to our own X25519 key (useful for local verification/vault)
  core::MeshProtocol peerProtocol = core::MeshProtocol::MeshCore;
  uint32_t peerNodeId = 0;  // For PeerE2EE lookup in MeshService peers
  const uint8_t* explicitX25519Pub32 = nullptr;  // Optional direct 32-byte X25519 key
  const char* peerLabel = nullptr;
  const char* title = nullptr;
  const char* body = nullptr;
  const char* passphrase = nullptr;  // Required for SealedDrop, optional for PeerE2EE
  uint32_t ttlSec = 3600U;           // 0=never, 300=5m, 3600=1h, 86400=24h
  bool burnAfterRead = true;
  bool transmitOverLora = true;  // False -> seal locally into vault / armored drop only
};

struct SecureTxProgress {
  bool active = false;
  uint32_t noteId = 0;
  SecureTransport transport = SecureTransport::MeshCore;
  uint8_t totalChunks = 0;
  uint8_t sentChunks = 0;
  uint8_t ackedChunks = 0;
  uint8_t retryRound = 0;
};

struct SecureRxProgress {
  bool active = false;
  uint32_t noteId = 0;
  SecureTransport transport = SecureTransport::MeshCore;
  uint8_t totalChunks = 0;
  uint8_t receivedChunks = 0;
};

using SecureNoteCallback = void (*)(const SecureVaultEntry& entry, void* ctx);

class SecureNoteService {
 public:
#if defined(LILYOS_COMPACT_RAM)
  static constexpr size_t kMaxNotes = 4;
  static constexpr size_t kMaxReassembly = 2;
#else
  static constexpr size_t kMaxNotes = 16;
  static constexpr size_t kMaxReassembly = 4;
#endif

  core::Error init(bsp::Bsp& bsp, radio::RadioService& radio, MeshService& mesh);
  void tick(uint32_t nowMs);

  // Incoming chunk/ACK router (called from MeshService RawDataCallback & Raw LoRa onRadioRx)
  void handleWireFrame(SecureTransport transport,
                       uint32_t fromNode,
                       const uint8_t* data,
                       size_t len,
                       float rssiDbm,
                       float snrDb,
                       uint8_t hops);
  void handleTxDone(uint32_t airtimeMs, bool ok);

  // Seal & queue LoRa chunked TX (outputs noteId on success)
  core::Error sendNote(const SecureSendRequest& req, uint32_t* outNoteId = nullptr);

  // Import an armored "OGSN1:<base64>" drop directly into the vault
  core::Error importArmoredNote(const char* armoredText, uint32_t* outNoteId = nullptr);

  // Decrypts a vault entry into caller-provided OpenedNote (uses internal PSRAM scratch).
  // Does NOT burn automatically unless burnImmediately == true (so UI can burn on Close).
  core::Error openNote(uint32_t noteId,
                       const char* passphrase,
                       core::secnote::OpenedNote& out,
                       bool burnImmediately = false);

  // Securely zeroes & permanently removes a note from RAM and LittleFS
  core::Error burnNote(uint32_t noteId);

  // Export sealed ciphertext as "OGSN1:<base64>" armored string
  size_t exportArmored(uint32_t noteId, char* out, size_t outCap) const;

  void setIncomingCallback(SecureNoteCallback cb, void* ctx) {
    incomingCb_ = cb;
    incomingCtx_ = ctx;
  }

  SecureTransport activeTransport() const;
  size_t count() const;
  const SecureVaultEntry* entryAt(size_t visibleIdx) const;
  const SecureVaultEntry* findById(uint32_t noteId) const;
  uint16_t unreadCount() const;
  uint32_t remainingTtlSec(const SecureVaultEntry& e, uint32_t nowMs) const;

  SecureTxProgress txProgress() const;
  SecureRxProgress rxProgress() const;
  uint32_t revision() const { return revision_; }
  void flushPersistence();

  // Shared PSRAM workspace for callers that want to open a note without putting ~1.5 KB on stack
  core::secnote::OpenedNote& openScratch() { return openScratch_; }
  void clearOpenScratch() { core::secnote::secureZero(&openScratch_, sizeof(openScratch_)); }

 private:
  struct ReassemblySlot {
    bool active = false;
    uint32_t noteId = 0;
    uint8_t totalChunks = 0;
    uint16_t rxMask = 0;
    uint32_t firstSeenMs = 0;
    uint32_t lastChunkMs = 0;
    SecureTransport transport = SecureTransport::MeshCore;
    uint32_t fromNode = 0;
    float rssiDbm = 0.0f;
    float snrDb = 0.0f;
    uint8_t hops = 0;
    bool wantAck = false;
    uint16_t totalBytes = 0;
    uint8_t buf[core::secnote::kMaxEnvelopeBytes]{};
  };

  struct ActiveTx {
    bool active = false;
    uint32_t noteId = 0;
    uint32_t toNode = 0xFFFFFFFFU;
    SecureTransport transport = SecureTransport::MeshCore;
    uint8_t totalChunks = 0;
    uint8_t nextChunkIdx = 0;
    uint8_t sentCount = 0;
    uint8_t retryRound = 0;
    uint16_t ackedMask = 0;
    bool expectAck = false;
    bool awaitingTxDone = false;
    uint32_t nextSendMs = 0;
    uint16_t blobLen = 0;
    uint8_t blob[core::secnote::kMaxEnvelopeBytes]{};
  };

  struct PendingAck {
    bool active = false;
    uint32_t sendAtMs = 0;
    uint32_t noteId = 0;
    uint32_t toNode = 0xFFFFFFFFU;
    uint8_t totalChunks = 0;
    uint16_t rxMask = 0;
    SecureTransport transport = SecureTransport::MeshCore;
  };

  SecureVaultEntry* findMut(uint32_t noteId);
  SecureVaultEntry* allocVaultSlot();
  void wipeEntry(SecureVaultEntry& e);
  void purgeExpired(uint32_t nowMs);
  void sendWireFrame(SecureTransport transport,
                     uint32_t toNode,
                     const uint8_t* frame,
                     size_t frameLen);
  void loadFromFs();
  void saveToFs();
  uint32_t currentEpochSec() const;
  static uint8_t popcount16(uint16_t mask);

  bsp::Bsp* bsp_ = nullptr;
  radio::RadioService* radio_ = nullptr;
  MeshService* mesh_ = nullptr;
  bool initialized_ = false;

  SecureVaultEntry vault_[kMaxNotes]{};
  ReassemblySlot rxSlots_[kMaxReassembly]{};
  ActiveTx tx_{};
  PendingAck pendingAck_{};

  bool dirtyFs_ = false;
  uint32_t lastSaveMs_ = 0;
  uint32_t lastReapMs_ = 0;
  uint32_t revision_ = 1;

  SecureNoteCallback incomingCb_ = nullptr;
  void* incomingCtx_ = nullptr;

  // Off-stack scratch buffers (live inside PSRAM service instance)
  uint8_t airBuf_[255]{};
  uint8_t chunkBuf_[core::secnote::kChunkFrameMax]{};
  uint8_t importBuf_[core::secnote::kMaxEnvelopeBytes]{};
  core::secnote::CodecScratch codecScratch_{};
  core::secnote::OpenedNote openScratch_{};
};

}  // namespace lily::mesh
