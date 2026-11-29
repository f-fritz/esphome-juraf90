#pragma once

#include <array>
#include <deque>
#include <string>

#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"

namespace esphome {
namespace jura_f90 {

// Counters read with RT:0000. Order must match COUNTERS in __init__.py.
enum Counter : uint8_t {
  COUNTER_CUPS_SINGLE = 0,
  COUNTER_CUPS_DOUBLE,
  COUNTER_CUPS_SMALL,
  COUNTER_CUPS_MEDIUM,
  COUNTER_CUPS_LARGE,
  COUNTER_DESCALINGS,
  COUNTER_CUPS_POWDER,
  COUNTER_RINSES,
  COUNTER_CLEANINGS,
  COUNTER_COUNT,
};

class JuraF90 : public PollingComponent, public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void update() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_counter_sensor(uint8_t index, sensor::Sensor *sens) {
    if (index < COUNTER_COUNT)
      this->counter_sensors_[index] = sens;
  }
  void set_last_response_sensor(text_sensor::TextSensor *sens) { this->last_response_sensor_ = sens; }

  /// Queue a command such as "AN:01" or "FA:06". "\r\n" is appended automatically.
  void send_command(const std::string &command);

 protected:
  enum class State : uint8_t { IDLE, SENDING, WAITING };

  void start_next_command_();
  void send_next_char_();
  void read_response_();
  void finish_command_();
  void handle_response_(const std::string &command, const std::string &response);
  void parse_counters_(const std::string &response);

  std::array<sensor::Sensor *, COUNTER_COUNT> counter_sensors_{};
  text_sensor::TextSensor *last_response_sensor_{nullptr};

  std::deque<std::string> queue_;
  State state_{State::IDLE};

  std::string current_command_;
  std::string tx_buffer_;
  size_t tx_index_{0};
  uint32_t last_char_sent_ms_{0};

  std::string rx_buffer_;
  uint8_t rx_char_{0};
  uint8_t rx_bit_{0};
  uint32_t wait_start_ms_{0};
};

}  // namespace jura_f90
}  // namespace esphome
