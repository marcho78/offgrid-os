#include "lily/radio/radio_service.hpp"

#include <Arduino.h>
#include <Preferences.h>
#include <cstdio>
#include <cstring>
#if defined(LILYOS_HAS_LORA_FEM)
#include <driver/rtc_io.h>
#endif
#include "lily/bsp/pins.hpp"

namespace lily::radio {

namespace {

constexpr const char* kNvsNamespace = "lilyos";
constexpr const char* kNvsRadioKey = "radio_v1";
constexpr const char* kNvsRadioMtKey = "rad_mt_v1";
constexpr const char* kNvsRadioMcKey = "rad_mc_v1";
constexpr const char* kNvsRadioRawKey = "rad_raw_v1";
constexpr const char* kNvsRadioRnodeKey = "rad_rns_v1";
constexpr const char* kNvsMtOkMqttKey = "mt_ok_mqtt";
constexpr uint32_t kAgcResetIntervalMs = 300000U;  // 5 minutes (idle-only)
constexpr uint32_t kAgcResetDeferMs = 10000U;      // Defer 10 s if mid-RX/TX

volatile bool gDio1Flag = false;

class DiagSx1262 final : public SX1262 {
 public:
  using SX1262::SX1262;
  uint8_t diagStatus() { return getStatus(); }
  uint16_t diagDeviceErrors() { return getDeviceErrors(); }
  int16_t diagClearIrq() { return clearIrqStatus(); }
  int16_t diagFixSensitivity(uint32_t bwHz) {
    // Semtech SX1262 Datasheet Errata 15.1 (reg 0x0889 bit 2):
    // Clear bit 2 for 500 kHz LoRa BW (Meshtastic LongTurbo/ShortTurbo), set bit 2 for < 500 kHz.
    uint8_t val = 0;
    int16_t st = readRegister(RADIOLIB_SX126X_REG_SENSITIVITY_CONFIG, &val, 1);
    if (st != RADIOLIB_ERR_NONE) return st;
    if (bwHz >= 499000U) {
      val &= static_cast<uint8_t>(~0x04U);
    } else {
      val |= 0x04U;
    }
    return writeRegister(RADIOLIB_SX126X_REG_SENSITIVITY_CONFIG, &val, 1);
  }
  uint8_t diagReadReg08B5() {
    uint8_t val = 0;
    readRegister(0x08B5U, &val, 1);
    return val;
  }
  int16_t diagApplyRxSensitivityPatch(uint8_t& outRegVal) {
    // Undocumented SX1262 register 0x08B5 bit 0 patch (Semtech/Heltec/Meshtastic #9571):
    // Improves SX1262 receiver sensitivity by ~2-3 dB.
    Module* m = getMod();
    if (m == nullptr) return RADIOLIB_ERR_UNKNOWN;
    const int16_t st = m->SPIsetRegValue(0x08B5U, 0x01U, 0, 0);
    outRegVal = diagReadReg08B5();
    return st;
  }
  int16_t diagResetAgc(float freqMhz,
                       uint32_t bwHz,
                       int8_t txPowerDbm,
                       bool boostedRxGain,
                       uint8_t& outRegVal) {
    // Matches official Meshtastic SX126xInterface::resetAGC():
    // Warm sleep powers down analog frontend to clear stuck AGC gain state.
    int16_t st = sleep(true);
    if (st != RADIOLIB_ERR_NONE) return st;

    st = standby(RADIOLIB_SX126X_STANDBY_RC, true);
    if (st != RADIOLIB_ERR_NONE) return st;

    st = calibrate(RADIOLIB_SX126X_CALIBRATE_ALL);
    if (st != RADIOLIB_ERR_NONE) return st;

    delay(5);
    const uint32_t startMs = millis();
    while (digitalRead(bsp::pins::kRadioBusy) == HIGH) {
      if ((millis() - startMs) > 50U) {
        return RADIOLIB_ERR_SPI_CMD_TIMEOUT;
      }
      yield();
    }

    // Calibrate(0x7F) resets image rejection and clears register 0x08B5 bit 0.
    st = calibrateImage(freqMhz);
    if (st != RADIOLIB_ERR_NONE) return st;

    setFrequency(freqMhz, true);
    setDio2AsRfSwitch(true);
    setCurrentLimit(140.0f);
    fixPaClamping(true);
    setOutputPower(txPowerDbm);
    setRxBoostedGainMode(boostedRxGain);
    diagFixSensitivity(bwHz);
    return diagApplyRxSensitivityPatch(outRegVal);
  }
};

}  // namespace

void IRAM_ATTR RadioService::onDio1Isr() {
  gDio1Flag = true;
}

RadioService::~RadioService() {
  if (radio_ != nullptr) {
    radio_->clearDio1Action();
    delete radio_;
    radio_ = nullptr;
  }
  delete module_;
  module_ = nullptr;
  delete hal_;
  hal_ = nullptr;
}

const char* RadioService::nvsKeyForProfile(core::RadioProfile profile) {
  switch (profile) {
    case core::RadioProfile::Meshtastic:
      return kNvsRadioMtKey;
    case core::RadioProfile::MeshCore:
      return kNvsRadioMcKey;
    case core::RadioProfile::Reticulum:
      return kNvsRadioRnodeKey;
    case core::RadioProfile::RawLoRa:
    default:
      return kNvsRadioRawKey;
  }
}

core::RadioConfig RadioService::defaultConfigForProfile(core::RadioProfile profile) {
  core::RadioConfig cfg = core::defaultRadioConfig();
  cfg.region = core::RegionId::US;
  if (profile == core::RadioProfile::Meshtastic) {
    core::applyPresetToConfig(cfg, core::ModemPresetId::MeshLongTurbo);
  } else if (profile == core::RadioProfile::MeshCore) {
    core::applyPresetToConfig(cfg, core::ModemPresetId::MeshCoreUsWest);
  } else if (profile == core::RadioProfile::Reticulum) {
    core::applyPresetToConfig(cfg, core::ModemPresetId::ReticulumDefault);
  } else {
    core::applyPresetToConfig(cfg, core::ModemPresetId::RawBalanced);
  }
  return core::sanitizeRadioConfig(cfg);
}

core::Error RadioService::loadConfigFromNvs() {
  for (size_t i = 0; i < kProfileCount; ++i) {
    savedProfiles_[i] = defaultConfigForProfile(static_cast<core::RadioProfile>(i));
  }

  Preferences prefs;
  if (!prefs.begin(kNvsNamespace, false)) {
    config_ = savedProfiles_[0];
    return core::Error::HardwareFault;
  }

  // Load each per-protocol saved radio profile
  for (size_t i = 0; i < kProfileCount; ++i) {
    const auto prof = static_cast<core::RadioProfile>(i);
    const char* key = nvsKeyForProfile(prof);
    core::RadioConfig raw{};
    if (prefs.isKey(key) && prefs.getBytes(key, &raw, sizeof(raw)) == sizeof(raw)) {
      raw.profile = prof;
      savedProfiles_[i] = core::sanitizeRadioConfig(raw);
    }
  }

  // Load currently active config and sync it into its per-protocol slot
  core::RadioConfig raw{};
  const bool hasKey = prefs.isKey(kNvsRadioKey);
  const size_t n = hasKey ? prefs.getBytes(kNvsRadioKey, &raw, sizeof(raw)) : 0U;
  if (n != sizeof(raw)) {
    config_ = savedProfiles_[0];
    prefs.putBytes(kNvsRadioKey, &config_, sizeof(config_));
  } else {
    config_ = core::sanitizeRadioConfig(raw);
  }
  const size_t activeIdx = static_cast<size_t>(config_.profile);
  if (activeIdx < kProfileCount) {
    savedProfiles_[activeIdx] = config_;
    prefs.putBytes(nvsKeyForProfile(config_.profile), &config_, sizeof(config_));
  }
  okToMqtt_ = prefs.getBool(kNvsMtOkMqttKey, true);

  prefs.end();
  return core::Error::Ok;
}

void RadioService::setOkToMqtt(bool ok) {
  okToMqtt_ = ok;
  Preferences prefs;
  if (prefs.begin(kNvsNamespace, false)) {
    prefs.putBool(kNvsMtOkMqttKey, okToMqtt_);
    prefs.end();
  }
}

core::Error RadioService::saveConfigToNvs() const {
  Preferences prefs;
  if (!prefs.begin(kNvsNamespace, false)) {
    return core::Error::HardwareFault;
  }
  const size_t wrote = prefs.putBytes(kNvsRadioKey, &config_, sizeof(config_));
  prefs.putBytes(nvsKeyForProfile(config_.profile), &config_, sizeof(config_));
  prefs.end();
  return (wrote == sizeof(config_)) ? core::Error::Ok : core::Error::HardwareFault;
}

const core::RadioConfig& RadioService::savedProfileConfig(core::RadioProfile profile) const {
  const size_t idx = static_cast<size_t>(profile);
  return savedProfiles_[idx < kProfileCount ? idx : 0];
}

core::Error RadioService::saveProfileConfig(core::RadioProfile profile,
                                            const core::RadioConfig& cfg) {
  core::RadioConfig clean = cfg;
  clean.profile = profile;
  clean = core::sanitizeRadioConfig(clean);
  if (config_.profile == profile) {
    return applyConfig(clean, true);
  }
  const size_t idx = static_cast<size_t>(profile);
  if (idx < kProfileCount) {
    savedProfiles_[idx] = clean;
  }
  Preferences prefs;
  if (prefs.begin(kNvsNamespace, false)) {
    prefs.putBytes(nvsKeyForProfile(profile), &clean, sizeof(clean));
    prefs.end();
  }
  return core::Error::Ok;
}

core::Error RadioService::switchProfile(core::RadioProfile target) {
  const size_t curIdx = static_cast<size_t>(config_.profile);
  if (curIdx < kProfileCount && !rnodeEphemeralActive_) {
    savedProfiles_[curIdx] = config_;
  }
  const size_t nextIdx = static_cast<size_t>(target);
  core::RadioConfig nextCfg =
      (nextIdx < kProfileCount) ? savedProfiles_[nextIdx] : defaultConfigForProfile(target);
  nextCfg.profile = target;
  if (metrics_.initialized && !metrics_.enabled) {
    metrics_.enabled = true;
  }
  return applyConfig(nextCfg, true);
}

void RadioService::femInit() {
#if defined(LILYOS_HAS_LORA_FEM)
  if (bsp::pins::kLoraPaPower < 0 || bsp::pins::kLoraPaEn < 0) {
    femType_ = core::LoraFemType::None;
    return;
  }
  rtc_gpio_hold_dis(static_cast<gpio_num_t>(bsp::pins::kLoraPaPower));
  pinMode(bsp::pins::kLoraPaPower, OUTPUT);
  digitalWrite(bsp::pins::kLoraPaPower, HIGH);
  delay(2);

  // Auto-detect Heltec V4.3 (KCT8103L, external pull-up on CSD=GPIO2) vs
  // Heltec V4.0/V4.2 (GC1109, no pull-up on CSD=GPIO2), matching Meshtastic LoRaFEMInterface.
  rtc_gpio_hold_dis(static_cast<gpio_num_t>(bsp::pins::kLoraPaEn));
  pinMode(bsp::pins::kLoraPaEn, INPUT);
  delay(2);

  if (digitalRead(bsp::pins::kLoraPaEn) == HIGH && bsp::pins::kLoraKct8103lCtx >= 0) {
    femType_ = core::LoraFemType::Kct8103l;
    rtc_gpio_hold_dis(static_cast<gpio_num_t>(bsp::pins::kLoraKct8103lCtx));
    pinMode(bsp::pins::kLoraPaEn, OUTPUT);
    digitalWrite(bsp::pins::kLoraPaEn, HIGH);
    pinMode(bsp::pins::kLoraKct8103lCtx, OUTPUT);
    digitalWrite(bsp::pins::kLoraKct8103lCtx, LOW);  // RX LNA enabled by default
  } else {
    femType_ = core::LoraFemType::Gc1109;
    pinMode(bsp::pins::kLoraPaEn, OUTPUT);
    digitalWrite(bsp::pins::kLoraPaEn, HIGH);
    if (bsp::pins::kLoraGc1109TxEn >= 0) {
      pinMode(bsp::pins::kLoraGc1109TxEn, OUTPUT);
      digitalWrite(bsp::pins::kLoraGc1109TxEn, LOW);
    }
  }
  Serial.printf("[RADIO] LoRa FEM detected: %s (max %d dBm)\n",
                core::loraFemName(femType_), static_cast<int>(maxTxPowerDbm()));
#else
  femType_ = core::LoraFemType::None;
#endif
}

void RadioService::femSetTxMode() {
#if defined(LILYOS_HAS_LORA_FEM)
  if (femType_ == core::LoraFemType::Gc1109) {
    digitalWrite(bsp::pins::kLoraPaEn, HIGH);
    if (bsp::pins::kLoraGc1109TxEn >= 0) {
      digitalWrite(bsp::pins::kLoraGc1109TxEn, HIGH);
    }
  } else if (femType_ == core::LoraFemType::Kct8103l) {
    digitalWrite(bsp::pins::kLoraPaEn, HIGH);
    if (bsp::pins::kLoraKct8103lCtx >= 0) {
      digitalWrite(bsp::pins::kLoraKct8103lCtx, HIGH);
    }
  }
#endif
}

void RadioService::femSetRxMode() {
#if defined(LILYOS_HAS_LORA_FEM)
  if (femType_ == core::LoraFemType::Gc1109) {
    digitalWrite(bsp::pins::kLoraPaEn, HIGH);
    if (bsp::pins::kLoraGc1109TxEn >= 0) {
      digitalWrite(bsp::pins::kLoraGc1109TxEn, LOW);
    }
  } else if (femType_ == core::LoraFemType::Kct8103l) {
    digitalWrite(bsp::pins::kLoraPaEn, HIGH);
    if (bsp::pins::kLoraKct8103lCtx >= 0) {
      digitalWrite(bsp::pins::kLoraKct8103lCtx, LOW);  // LNA active
    }
  }
#endif
}

void RadioService::femSetSleepMode() {
#if defined(LILYOS_HAS_LORA_FEM)
  if (femType_ == core::LoraFemType::Gc1109) {
    digitalWrite(bsp::pins::kLoraPaEn, LOW);
    if (bsp::pins::kLoraGc1109TxEn >= 0) {
      digitalWrite(bsp::pins::kLoraGc1109TxEn, LOW);
    }
  } else if (femType_ == core::LoraFemType::Kct8103l) {
    digitalWrite(bsp::pins::kLoraPaEn, LOW);
    if (bsp::pins::kLoraKct8103lCtx >= 0) {
      digitalWrite(bsp::pins::kLoraKct8103lCtx, LOW);
    }
  }
#endif
}

int8_t RadioService::effectiveSx1262PowerDbm(int8_t requestedDbm) const {
  return core::femConvertTxPowerDbm(femType_, requestedDbm);
}

core::Error RadioService::init(bsp::Bsp& bsp) {
  bsp_ = &bsp;
  femInit();
  loadConfigFromNvs();

  for (size_t i = 0; i < kRssiHistoryLen; ++i) {
    rssiHistory_[i] = -120;
  }
  rssiHead_ = 0;
  rssiCount_ = 0;

  if (hal_ == nullptr) {
    hal_ = new LilyRadioHal(bsp.spi());
    module_ = new Module(hal_, bsp::pins::kRadioCs, bsp::pins::kRadioDio1, bsp::pins::kRadioRst,
                         bsp::pins::kRadioBusy);
    radio_ = new DiagSx1262(module_);
  }

  gDio1Flag = false;
  const float freqMhz = static_cast<float>(config_.freqKhz) / 1000.0f;
  const float bwKhz = static_cast<float>(config_.bwHz) / 1000.0f;
  const int8_t sxPower = effectiveSx1262PowerDbm(config_.txPowerDbm);

  // SX1262: 1.8V TCXO on DIO3, DC-DC buck regulator (useRegulatorLDO=false)
  const int16_t state =
      radio_->begin(freqMhz, bwKhz, config_.sf, config_.crDenom, config_.syncWord,
                    sxPower, config_.preambleLen, 1.8f, false);
  metrics_.lastDriverCode = state;
  if (state != RADIOLIB_ERR_NONE) {
    metrics_.initialized = false;
    metrics_.enabled = false;
    return core::Error::HardwareFault;
  }

  radio_->setDio2AsRfSwitch(true);
  radio_->setCurrentLimit(140.0f);
  radio_->setDio1Action(onDio1Isr);

  metrics_.initialized = true;
  metrics_.enabled = true;

  const core::Error cfgErr = configureHardware(config_);
  if (cfgErr != core::Error::Ok) {
    return cfgErr;
  }
  lastAgcResetMs_ = millis();
  return startRxMode();
}

void RadioService::applyRxSensitivityPatch() {
  if (radio_ == nullptr || !metrics_.initialized) return;
  auto* drv = static_cast<DiagSx1262*>(radio_);
  uint8_t regVal = 0;
  const int16_t st = drv->diagApplyRxSensitivityPatch(regVal);
  metrics_.reg08B5 = regVal;
  metrics_.rxPatchApplied = (st == RADIOLIB_ERR_NONE) && ((regVal & 0x01U) != 0U);
}

bool RadioService::tryResetAgc(uint32_t nowMs, bool force) {
  if (!metrics_.initialized || !metrics_.enabled || radio_ == nullptr) return false;
  if (metrics_.transmitting || gDio1Flag || digitalRead(bsp::pins::kRadioDio1) == HIGH) {
    if (!force) {
      lastAgcResetMs_ = nowMs - (kAgcResetIntervalMs - kAgcResetDeferMs);
    }
    return false;
  }
  const uint32_t irq = radio_->getIrqFlags();
  constexpr uint32_t kActiveMask = RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED |
                                   RADIOLIB_SX126X_IRQ_HEADER_VALID |
                                   RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_TX_DONE;
  if ((irq & kActiveMask) != 0U) {
    if (!force) {
      lastAgcResetMs_ = nowMs - (kAgcResetIntervalMs - kAgcResetDeferMs);
    }
    return false;
  }

  auto* drv = static_cast<DiagSx1262*>(radio_);
  const float freqMhz = static_cast<float>(config_.freqKhz) / 1000.0f;
  uint8_t regVal = 0;
  const int16_t st = drv->diagResetAgc(freqMhz, config_.bwHz,
                                       effectiveSx1262PowerDbm(config_.txPowerDbm),
                                       config_.boostedRxGain, regVal);
  metrics_.lastDriverCode = st;
  metrics_.reg08B5 = regVal;
  metrics_.rxPatchApplied = (st == RADIOLIB_ERR_NONE) && ((regVal & 0x01U) != 0U);
  lastAgcResetMs_ = nowMs;
  if (st == RADIOLIB_ERR_NONE) {
    ++metrics_.agcResetCount;
  }
  startRxMode();
  Serial.printf("[RADIO] SX1262 AGC reset #%lu st=%d 0x8B5=0x%02x devErr=0x%04x\n",
                static_cast<unsigned long>(metrics_.agcResetCount), static_cast<int>(st),
                static_cast<unsigned>(metrics_.reg08B5),
                static_cast<unsigned>(drv->diagDeviceErrors()));
  return st == RADIOLIB_ERR_NONE;
}

bool RadioService::resetAgcNow() {
  return tryResetAgc(millis(), true);
}

core::Error RadioService::configureHardware(const core::RadioConfig& cfg) {
  if (!metrics_.initialized || radio_ == nullptr) {
    return core::Error::NotInitialized;
  }
  radio_->standby();
  metrics_.transmitting = false;
  metrics_.listening = false;

  const float freqMhz = (exactFreqHz_ != 0U)
                            ? (static_cast<float>(exactFreqHz_) / 1000000.0f)
                            : (static_cast<float>(cfg.freqKhz) / 1000.0f);
  int16_t st = radio_->setFrequency(freqMhz);
  if (st == RADIOLIB_ERR_NONE) {
    st = radio_->setBandwidth(static_cast<float>(cfg.bwHz) / 1000.0f);
  }
  if (st == RADIOLIB_ERR_NONE) {
    st = radio_->setSpreadingFactor(cfg.sf);
  }
  if (st == RADIOLIB_ERR_NONE) {
    st = radio_->setCodingRate(cfg.crDenom);
  }
  if (st == RADIOLIB_ERR_NONE) {
    st = radio_->setSyncWord(cfg.syncWord);
  }
  if (st == RADIOLIB_ERR_NONE) {
    st = radio_->setOutputPower(effectiveSx1262PowerDbm(cfg.txPowerDbm));
  }
  if (st == RADIOLIB_ERR_NONE) {
    // Official MeshCore v1.14+ uses 32-symbol preambles for SF <= 8 so duty-cycled repeaters catch TX
    const uint16_t effPreamble =
        (cfg.profile == core::RadioProfile::MeshCore && cfg.sf <= 8U && cfg.preambleLen < 32U)
            ? 32U
            : cfg.preambleLen;
    st = radio_->setPreambleLength(effPreamble);
  }
  if (st == RADIOLIB_ERR_NONE) {
    st = radio_->setCRC(cfg.crcEnabled ? 2 : 0);
  }
  if (st == RADIOLIB_ERR_NONE) {
    st = radio_->invertIQ(cfg.invertIq);
  }
  if (st == RADIOLIB_ERR_NONE) {
    st = radio_->setRxBoostedGainMode(cfg.boostedRxGain);
  }
  if (st == RADIOLIB_ERR_NONE) {
    // Semtech SX1262 Errata 15.1 (reg 0x0889): RadioLib only calls fixSensitivity() on TX,
    // so apply it explicitly here for 500 kHz LongTurbo vs <500 kHz RX!
    static_cast<DiagSx1262*>(radio_)->diagFixSensitivity(cfg.bwHz);
    applyRxSensitivityPatch();
  }

  metrics_.lastDriverCode = st;
  return (st == RADIOLIB_ERR_NONE) ? core::Error::Ok : core::Error::HardwareFault;
}

core::Error RadioService::startRxMode() {
  if (!metrics_.initialized || !metrics_.enabled || radio_ == nullptr) {
    return core::Error::NotInitialized;
  }
  femSetRxMode();
  gDio1Flag = false;
  int16_t st = RADIOLIB_ERR_NONE;
  if (config_.powerSaveRx) {
    st = radio_->startReceiveDutyCycleAuto();
  } else {
    st = radio_->startReceive();
  }
  metrics_.lastDriverCode = st;
  metrics_.transmitting = false;
  metrics_.listening = (st == RADIOLIB_ERR_NONE);
  return (st == RADIOLIB_ERR_NONE) ? core::Error::Ok : core::Error::HardwareFault;
}

core::Error RadioService::applyConfig(const core::RadioConfig& cfg, bool saveToNvs) {
  exactFreqHz_ = 0U;
  rnodeEphemeralActive_ = false;
  config_ = core::sanitizeRadioConfig(cfg, maxTxPowerDbm());
  const size_t idx = static_cast<size_t>(config_.profile);
  if (idx < kProfileCount) {
    savedProfiles_[idx] = config_;
  }
  if (saveToNvs) {
    saveConfigToNvs();
  }
  if (!metrics_.initialized) {
    return core::Error::NotInitialized;
  }
  const core::Error err = configureHardware(config_);
  if (err != core::Error::Ok) {
    return err;
  }
  lastAgcResetMs_ = millis();
  if (metrics_.enabled) {
    return startRxMode();
  }
  radio_->sleep(true);
  femSetSleepMode();
  return core::Error::Ok;
}

core::Error RadioService::applyRNodeRfConfig(uint32_t freqHz,
                                             uint32_t bwHz,
                                             uint8_t sf,
                                             uint8_t crDenom,
                                             int8_t txPowerDbm,
                                             uint16_t preambleSymbols,
                                             bool radioOn) {
  const size_t prevIdx = static_cast<size_t>(config_.profile);
  if (prevIdx < kProfileCount && !rnodeEphemeralActive_) {
    savedProfiles_[prevIdx] = config_;
  }

  core::RadioConfig next = savedProfiles_[static_cast<size_t>(core::RadioProfile::Reticulum)];
  next.profile = core::RadioProfile::Reticulum;
  next.preset = core::ModemPresetId::ReticulumDefault;
  const uint32_t clampedHz =
      (freqHz < 150000000U) ? 150000000U : ((freqHz > 960000000U) ? 960000000U : freqHz);
  next.freqKhz = (clampedHz + 500U) / 1000U;
  if (!core::isFrequencyInRegion(next.region, next.freqKhz)) {
    next.region = core::RegionId::Wideband;
  }
  next.bwHz = core::rnode::snapBandwidthHz(bwHz);
  next.sf = (sf < 5U) ? 5U : ((sf > 12U) ? 12U : sf);
  next.crDenom = (crDenom < 5U) ? 5U : ((crDenom > 8U) ? 8U : crDenom);
  const int8_t maxPwr = maxTxPowerDbm();
  next.txPowerDbm = (txPowerDbm < -9) ? -9 : ((txPowerDbm > maxPwr) ? maxPwr : txPowerDbm);
  next.preambleLen =
      (preambleSymbols < core::rnode::kMinPreambleSymbols)
          ? core::rnode::kMinPreambleSymbols
          : ((preambleSymbols > 256U) ? 256U : preambleSymbols);
  next.syncWord = core::rnode::kDefaultSyncWord;
  next.crcEnabled = true;
  next.invertIq = false;

  exactFreqHz_ = clampedHz;
  rnodeEphemeralActive_ = true;
  config_ = core::sanitizeRadioConfig(next, maxPwr);
  metrics_.enabled = radioOn;

  if (!metrics_.initialized) {
    return core::Error::NotInitialized;
  }
  if (!radioOn) {
    metrics_.transmitting = false;
    metrics_.listening = false;
    radio_->sleep(true);
    femSetSleepMode();
    return core::Error::Ok;
  }
  const core::Error err = configureHardware(config_);
  if (err != core::Error::Ok) {
    return err;
  }
  lastAgcResetMs_ = millis();
  return startRxMode();
}

core::Error RadioService::setEnabled(bool on) {
  if (!metrics_.initialized || radio_ == nullptr) {
    metrics_.enabled = false;
    return core::Error::NotInitialized;
  }
  if (metrics_.enabled == on) {
    return core::Error::Ok;
  }
  metrics_.enabled = on;
  if (!on) {
    metrics_.transmitting = false;
    metrics_.listening = false;
    radio_->sleep(true);
    femSetSleepMode();
    return core::Error::Ok;
  }
  radio_->standby();
  const core::Error err = configureHardware(config_);
  if (err != core::Error::Ok) {
    return err;
  }
  return startRxMode();
}

void RadioService::setListenOnly(bool listenOnly) {
  metrics_.listenOnly = listenOnly;
}

core::Error RadioService::transmit(const uint8_t* data, size_t len) {
  if (!metrics_.initialized || !metrics_.enabled || radio_ == nullptr) {
    return core::Error::NotInitialized;
  }
  if (metrics_.listenOnly) {
    return core::Error::Blocked;
  }
  if (metrics_.transmitting) {
    return core::Error::BusBusy;
  }
  if (data == nullptr || len == 0 || len > RadioPacket::kMaxPayload) {
    return core::Error::InvalidArg;
  }

  // Record outgoing packet immediately in log
  scratchPkt_ = RadioPacket{};
  std::memcpy(scratchPkt_.data, data, len);
  scratchPkt_.len = static_cast<uint8_t>(len);
  scratchPkt_.timestampMs = millis();
  scratchPkt_.isTx = true;
  pushPacketLog(scratchPkt_);

  const auto est = core::computeLinkBudget(config_.bwHz, config_.sf, config_.crDenom,
                                           config_.txPowerDbm, config_.preambleLen, len,
                                           config_.crcEnabled);
  txTimeoutMs_ = static_cast<uint32_t>(est.airtimeMs * 3.0f) + 2500U;
  if (txTimeoutMs_ < 4000U) {
    txTimeoutMs_ = 4000U;
  }

  gDio1Flag = false;
  txStartMs_ = millis();
  femSetTxMode();
  // RadioLib startTransmit takes non-const pointer in some versions; copy to member buffer
  std::memcpy(txScratch_, data, len);
  const int16_t st = radio_->startTransmit(txScratch_, len);
  metrics_.lastDriverCode = st;
  if (st != RADIOLIB_ERR_NONE) {
    startRxMode();
    return core::Error::HardwareFault;
  }
  metrics_.transmitting = true;
  metrics_.listening = false;
  return core::Error::Ok;
}

core::Error RadioService::sendTestPing(const char* nodeName) {
  ++pingSeq_;
  char payload[64];
  const int n = snprintf(payload, sizeof(payload), "LILY PING %s #%lu",
                         (nodeName != nullptr && nodeName[0] != '\0') ? nodeName : "TDK",
                         static_cast<unsigned long>(pingSeq_));
  if (n <= 0) {
    return core::Error::InvalidArg;
  }
  return transmit(reinterpret_cast<const uint8_t*>(payload), static_cast<size_t>(n));
}

void RadioService::handleDio1Event(uint32_t nowMs) {
  if (metrics_.transmitting) {
    const int16_t st = radio_->finishTransmit();
    metrics_.lastDriverCode = st;
    metrics_.transmitting = false;
    metrics_.lastTxAirtimeMs = nowMs - txStartMs_;
    metrics_.lastActivityMs = nowMs;
    const bool ok = (st == RADIOLIB_ERR_NONE);
    if (ok) {
      ++metrics_.txCount;
    }
    startRxMode();
    if (txCb_ != nullptr) {
      txCb_(metrics_.lastTxAirtimeMs, ok, txCtx_);
    }
    return;
  }

  // Receive completion
  scratchPkt_ = RadioPacket{};
  const size_t rawLen = radio_->getPacketLength();
  const size_t readLen =
      (rawLen == 0 || rawLen > RadioPacket::kMaxPayload) ? RadioPacket::kMaxPayload : rawLen;
  const int16_t st = radio_->readData(scratchPkt_.data, readLen);
  metrics_.lastDriverCode = st;

  scratchPkt_.len = static_cast<uint8_t>(readLen);
  scratchPkt_.rssiDbm = radio_->getRSSI(true);
  scratchPkt_.snrDb = radio_->getSNR();
  scratchPkt_.timestampMs = nowMs;
  scratchPkt_.isTx = false;
  scratchPkt_.crcError = (st == RADIOLIB_ERR_CRC_MISMATCH);

  if (st == RADIOLIB_ERR_NONE || st == RADIOLIB_ERR_CRC_MISMATCH) {
    metrics_.lastRssiDbm = scratchPkt_.rssiDbm;
    metrics_.lastSnrDb = scratchPkt_.snrDb;
    metrics_.lastActivityMs = nowMs;
    pushRssiSample(scratchPkt_.rssiDbm);
    if (scratchPkt_.crcError) {
      ++metrics_.crcErrCount;
    } else {
      ++metrics_.rxCount;
    }
    pushPacketLog(scratchPkt_);
    if (rxCb_ != nullptr) {
      rxCb_(scratchPkt_, rxCtx_);
    }
  }

  if (st != RADIOLIB_ERR_NONE && st != RADIOLIB_ERR_CRC_MISMATCH) {
    static_cast<DiagSx1262*>(radio_)->diagClearIrq();
  }
  // Never abort a synchronous reply TX (e.g., Reticulum PROOF/LRPROOF) started inside rxCb_
  if (!metrics_.transmitting) {
    startRxMode();
  }
}

RadioHardwareDiag RadioService::readHardwareDiag() {
  RadioHardwareDiag d{};
  d.dio1Level = static_cast<uint8_t>(digitalRead(bsp::pins::kRadioDio1));
  d.busyLevel = static_cast<uint8_t>(digitalRead(bsp::pins::kRadioBusy));
  if (radio_ == nullptr || !metrics_.initialized) {
    return d;
  }
  auto* drv = static_cast<DiagSx1262*>(radio_);
  d.statusByte = drv->diagStatus();
  d.chipMode = static_cast<uint8_t>((d.statusByte >> 4) & 0x07U);
  d.deviceErrors = drv->diagDeviceErrors();
  d.irqFlags = radio_->getIrqFlags();
  d.reg08B5 = drv->diagReadReg08B5();
  d.rssiInstDbm = radio_->getRSSI(false);
  return d;
}

void RadioService::tick(uint32_t nowMs) {
  if (!metrics_.initialized || !metrics_.enabled || radio_ == nullptr) {
    return;
  }

  if (gDio1Flag || digitalRead(bsp::pins::kRadioDio1) == HIGH) {
    gDio1Flag = false;
    handleDio1Event(nowMs);
  } else if (metrics_.transmitting && (nowMs - txStartMs_) >= txTimeoutMs_) {
    // Watchdog recovery if TX IRQ never arrived
    radio_->finishTransmit();
    metrics_.transmitting = false;
    startRxMode();
    if (txCb_ != nullptr) {
      txCb_(nowMs - txStartMs_, false, txCtx_);
    }
  }

  // Sample live channel RSSI noise floor every 1 second while listening
  if (metrics_.listening && !metrics_.transmitting && (nowMs - lastRssiSampleMs_) >= 1000U) {
    lastRssiSampleMs_ = nowMs;
    const float rssi = radio_->getRSSI(false);
    if (rssi > -150.0f && rssi < 10.0f) {
      metrics_.instantRssiDbm = rssi;
      pushRssiSample(rssi);
    }
  }

  // Self-healing SX1262 RX watchdog every 5s: recover missed RX_DONE IRQ or accidental STDBY exit
  if (metrics_.listening && !metrics_.transmitting && (nowMs - lastRxWatchdogMs_) >= 5000U) {
    lastRxWatchdogMs_ = nowMs;
    auto* drv = static_cast<DiagSx1262*>(radio_);
    const uint32_t irq = radio_->getIrqFlags();
    if ((irq & (RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_CRC_ERR)) != 0U) {
      Serial.printf("[RADIO] Watchdog caught missed RX IRQ=0x%04lx\n",
                    static_cast<unsigned long>(irq));
      handleDio1Event(nowMs);
    } else {
      const uint8_t stByte = drv->diagStatus();
      const uint8_t chipMode = static_cast<uint8_t>((stByte >> 4) & 0x07U);
      // SX1262 chipMode 5 = RX, 4 = FS, 6 = TX; if dropped back to STDBY (2/3), re-enter RX
      if (chipMode != 5U && chipMode != 6U) {
        Serial.printf("[RADIO] Watchdog: SX1262 left RX (mode=%u, err=0x%04x) -> restarting RX\n",
                      static_cast<unsigned>(chipMode),
                      static_cast<unsigned>(drv->diagDeviceErrors()));
        startRxMode();
      }
    }
  }

  // Periodic SX1262 AGC recalibration when idle (prevents RX desensitization in noisy RF)
  if (metrics_.listening && !metrics_.transmitting &&
      (nowMs - lastAgcResetMs_) >= kAgcResetIntervalMs) {
    tryResetAgc(nowMs, false);
  }
}

void RadioService::pushRssiSample(float rssiDbm) {
  int32_t clamped = static_cast<int32_t>(rssiDbm);
  if (clamped < -128) clamped = -128;
  if (clamped > -10) clamped = -10;
  rssiHistory_[rssiHead_] = static_cast<int8_t>(clamped);
  rssiHead_ = (rssiHead_ + 1U) % kRssiHistoryLen;
  if (rssiCount_ < kRssiHistoryLen) {
    ++rssiCount_;
  }
}

size_t RadioService::copyRssiHistory(int8_t* outDbm, size_t outLen) const {
  if (outDbm == nullptr || outLen == 0 || rssiCount_ == 0) {
    return 0;
  }
  const size_t n = (rssiCount_ < outLen) ? rssiCount_ : outLen;
  const size_t start = (rssiHead_ + kRssiHistoryLen - n) % kRssiHistoryLen;
  for (size_t i = 0; i < n; ++i) {
    outDbm[i] = rssiHistory_[(start + i) % kRssiHistoryLen];
  }
  return n;
}

void RadioService::pushPacketLog(const RadioPacket& pkt) {
  packetLog_[logHead_] = pkt;
  logHead_ = (logHead_ + 1U) % kPacketLogCap;
  if (logCount_ < kPacketLogCap) {
    ++logCount_;
  }
}

const RadioPacket* RadioService::packetLogAt(size_t chronoIndex) const {
  if (chronoIndex >= logCount_) {
    return nullptr;
  }
  const size_t start = (logHead_ + kPacketLogCap - logCount_) % kPacketLogCap;
  return &packetLog_[(start + chronoIndex) % kPacketLogCap];
}

void RadioService::clearPacketLog() {
  logHead_ = 0;
  logCount_ = 0;
}

uint8_t RadioService::rssiToSignalBars(float rssiDbm, bool enabled) {
  if (!enabled) {
    return 0;
  }
  if (rssiDbm >= -85.0f) return 4;
  if (rssiDbm >= -100.0f) return 3;
  if (rssiDbm >= -112.0f) return 2;
  if (rssiDbm >= -124.0f) return 1;
  return 1;
}

}  // namespace lily::radio
