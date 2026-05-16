#pragma once
#include "esphome/core/component.h"
#include "esphome/core/log.h"
#include "esphome/components/climate/climate.h"
#include "esphome/components/uart/uart.h"

namespace esphome {
namespace breezair {

using namespace climate;

// ── MagIQcool 11629F / Breezair MITM relay ───────────────────────────────────
//
// Protocol: write to slave 0x01, register 0x0031
//   0x0000       = Power OFF
//   0x0002       = Cooling mode (pump + auto fan)
//   N * 0x10     = Fan-only, speed N  (N = 1..10)
//
// ESP32 sits between wall panel (S2/panel_uart) and cooler (S1/cooler_uart).
// Relays every byte. When HA sets ha_value_, every panel→cooler write to
// register 0x0031 is substituted with ha_value_ (persistent override).
// A physical panel button press (panel value actually changes) clears the
// override and returns control to the panel.
// If no panel write arrives within INJECT_TIMEOUT_MS, the command is sent
// directly to the cooler so HA works even with the panel disconnected.
//
// Note: the panel display cannot be updated externally — it is driven purely
// by the panel's own state machine and ignores incoming Modbus writes.

static const char *const TAG = "breezair";

static const uint8_t  SLAVE_ID          = 0x01;
static const uint8_t  FN_WRITE          = 0x10;
static const uint8_t  REG_HI            = 0x00;
static const uint8_t  REG_LO            = 0x31;
static const int      PIN_S1_DERE       = 12;   // GPIO12 / D5 — cooler bus
static const int      PIN_S2_DERE       = 14;   // GPIO14 / D6 — panel  bus
static const uint32_t FRAME_GAP_MS      = 20;
static const uint32_t INJECT_TIMEOUT_MS = 200;

static uint16_t breezair_crc(uint8_t *buf, int len) {
  uint16_t crc = 0xFFFF;
  for (int i = 0; i < len; i++) {
    crc ^= buf[i];
    for (int b = 0; b < 8; b++)
      crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : (crc >> 1);
  }
  return crc;
}

class BreezairClimate : public Component, public Climate {
 public:
  void set_cooler_uart(uart::UARTComponent *u) { cooler_ = u; }
  void set_panel_uart(uart::UARTComponent *u)  { panel_  = u; }

  void setup() override {
    pinMode(PIN_S1_DERE, OUTPUT); digitalWrite(PIN_S1_DERE, LOW);
    pinMode(PIN_S2_DERE, OUTPUT); digitalWrite(PIN_S2_DERE, LOW);
    this->mode = CLIMATE_MODE_OFF;
    this->publish_state();
  }

  ClimateTraits traits() override {
    auto t = ClimateTraits();
    t.set_supported_modes({
      CLIMATE_MODE_OFF,
      CLIMATE_MODE_COOL,
      CLIMATE_MODE_FAN_ONLY,
    });
    t.set_supported_custom_fan_modes(std::vector<const char*>{"1","2","3","4","5","6","7","8","9","10"});
    return t;
  }

  void control(const ClimateCall &call) override {
    if (call.get_mode().has_value())
      this->mode = *call.get_mode();
    if (call.has_custom_fan_mode())
      this->set_custom_fan_mode_(call.get_custom_fan_mode().c_str());
    ha_value_      = encode_();
    ha_needs_send_ = true;
    ha_set_time_   = millis();
    this->publish_state();
  }

  void loop() override {
    uint32_t now = millis();
    if (ha_needs_send_ && (now - ha_set_time_) >= INJECT_TIMEOUT_MS)
      send_direct_();
    panel_to_cooler_(now);
    cooler_to_panel_(now);
  }

 protected:
  uart::UARTComponent *cooler_{nullptr};
  uart::UARTComponent *panel_{nullptr};

  uint8_t  s2buf_[32]; int s2len_ = 0; uint32_t s2last_ = 0;
  uint8_t  s1buf_[32]; int s1len_ = 0; uint32_t s1last_ = 0;

  uint16_t ha_value_      = 0xFFFF;
  bool     ha_needs_send_ = false;
  uint32_t ha_set_time_   = 0;

  uint16_t last_panel_value_ = 0xFFFF;

  uint16_t encode_() {
    if (this->mode == CLIMATE_MODE_OFF)  return 0x0000;
    if (this->mode == CLIMATE_MODE_COOL) return 0x0002;
    int speed = 5;
    if (this->has_custom_fan_mode())
      speed = std::max(1, std::min(10, atoi(this->get_custom_fan_mode().c_str())));
    return (uint16_t)(speed * 0x10);
  }

  void apply_(uint16_t val) {
    if (val == 0x0000) {
      this->mode = CLIMATE_MODE_OFF;
    } else if (val == 0x0002) {
      this->mode = CLIMATE_MODE_COOL;
    } else if ((val & 0x000F) == 0 && val >= 0x0010 && val <= 0x00A0) {
      this->mode = CLIMATE_MODE_FAN_ONLY;
      char buf[3];
      snprintf(buf, sizeof(buf), "%d", val >> 4);
      this->set_custom_fan_mode_(buf);
    }
    this->publish_state();
  }

  void send_direct_() {
    uint8_t cmd[11];
    cmd[0] = SLAVE_ID; cmd[1] = FN_WRITE;
    cmd[2] = REG_HI;   cmd[3] = REG_LO;
    cmd[4] = 0x00;     cmd[5] = 0x01;
    cmd[6] = 0x02;
    cmd[7] = (ha_value_ >> 8) & 0xFF;
    cmd[8] =  ha_value_       & 0xFF;
    uint16_t crc = breezair_crc(cmd, 9);
    cmd[9]  = crc & 0xFF;
    cmd[10] = (crc >> 8) & 0xFF;

    ESP_LOGI(TAG, "direct send val=0x%04X", ha_value_);
    digitalWrite(PIN_S1_DERE, HIGH);
    cooler_->write_array(cmd, 11);
    cooler_->flush();
    delayMicroseconds(200);
    digitalWrite(PIN_S1_DERE, LOW);
    ha_needs_send_ = false;
  }

  void panel_to_cooler_(uint32_t now) {
    while (panel_->available() && s2len_ < 32) {
      uint8_t b; panel_->read_byte(&b);
      s2buf_[s2len_++] = b; s2last_ = now;
    }
    if (s2len_ == 0 || (now - s2last_) < FRAME_GAP_MS) return;

    if (s2len_ >= 11
        && s2buf_[0] == SLAVE_ID && s2buf_[1] == FN_WRITE
        && s2buf_[2] == REG_HI   && s2buf_[3] == REG_LO) {

      uint16_t raw_val = ((uint16_t)s2buf_[7] << 8) | s2buf_[8];
      bool panel_changed = (raw_val != last_panel_value_);
      last_panel_value_ = raw_val;

      if (ha_value_ != 0xFFFF) {
        if (panel_changed) {
          // Physical button press: panel takes back control
          ha_value_      = 0xFFFF;
          ha_needs_send_ = false;
          apply_(raw_val);
        } else {
          // Heartbeat: substitute with HA value
          ha_needs_send_ = false;
          s2buf_[7] = (ha_value_ >> 8) & 0xFF;
          s2buf_[8] =  ha_value_       & 0xFF;
          uint16_t crc = breezair_crc(s2buf_, s2len_ - 2);
          s2buf_[s2len_ - 2] = crc & 0xFF;
          s2buf_[s2len_ - 1] = (crc >> 8) & 0xFF;
          ESP_LOGD(TAG, "substituted val=0x%04X", ha_value_);
        }
      } else if (panel_changed) {
        apply_(raw_val);
      }
    }

    digitalWrite(PIN_S1_DERE, HIGH);
    cooler_->write_array(s2buf_, s2len_);
    cooler_->flush();
    delayMicroseconds(200);
    digitalWrite(PIN_S1_DERE, LOW);
    s2len_ = 0;
  }

  void cooler_to_panel_(uint32_t now) {
    while (cooler_->available() && s1len_ < 32) {
      uint8_t b; cooler_->read_byte(&b);
      s1buf_[s1len_++] = b; s1last_ = now;
    }
    if (s1len_ == 0 || (now - s1last_) < FRAME_GAP_MS) return;

    ESP_LOGD(TAG, "cooler->panel %d bytes: %02X %02X %02X %02X",
             s1len_, s1buf_[0], s1buf_[1], s1buf_[2], s1buf_[3]);

    digitalWrite(PIN_S2_DERE, HIGH);
    panel_->write_array(s1buf_, s1len_);
    panel_->flush();
    delayMicroseconds(200);
    digitalWrite(PIN_S2_DERE, LOW);
    s1len_ = 0;
  }
};

}  // namespace breezair
}  // namespace esphome
