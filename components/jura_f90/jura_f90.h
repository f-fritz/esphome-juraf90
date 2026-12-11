#pragma once

#include <array>
#include <deque>
#include <string>

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"

#ifdef USE_JURA_F90_WEB_PAGE
#include "esphome/components/web_server_base/web_server_base.h"
#endif

namespace esphome {
namespace jura_f90 {

// Numeric fields of the RT:00 page. Order must match COUNTERS in __init__.py.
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
  COUNTER_BREWS_SINCE_CLEANING,
  COUNTER_GROUNDS_CONTAINER_LEVEL,
  COUNTER_COUNT,
};

// Status flags read from RR: registers. Order must match BINARY_SENSORS in __init__.py.
enum Flag : uint8_t {
  FLAG_POWER = 0,
  FLAG_TRAY_MISSING,
  FLAG_WATER_LOW,
  FLAG_REFILL_BEANS,
  FLAG_HEATED_UP,
  FLAG_REQUIRES_RINSE_NOW,
  FLAG_REQUIRES_RINSE_LATER,
  FLAG_LAMPS,
  FLAG_COUNT,
};

#ifdef USE_JURA_F90_WEB_PAGE
// Serves the gzipped page from components/jura_f90/web at "/" and "/simple". It is registered before
// web_server's own handler, so it takes "/" over; /events and the REST API stay with
// web_server, and its authentication applies here too.
class WebPageHandler : public AsyncWebHandler {
 public:
  WebPageHandler(const uint8_t *data, size_t size) : data_(data), size_(size) {}
  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleRequest(AsyncWebServerRequest *request) override;

 protected:
  const uint8_t *data_;
  size_t size_;
};
#endif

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
  void set_flag_sensor(uint8_t index, binary_sensor::BinarySensor *sens) {
    if (index < FLAG_COUNT)
      this->flag_sensors_[index] = sens;
  }
  void set_grounds_container_percent_sensor(sensor::Sensor *sens) { this->grounds_percent_sensor_ = sens; }
  void set_grounds_container_capacity(uint8_t capacity) { this->grounds_capacity_ = capacity; }
  uint8_t get_grounds_container_capacity() const { return this->grounds_capacity_; }
  void set_cup_size_sensor(text_sensor::TextSensor *sens) { this->cup_size_sensor_ = sens; }
  void set_strength_sensor(text_sensor::TextSensor *sens) { this->strength_sensor_ = sens; }
  void set_last_response_sensor(text_sensor::TextSensor *sens) { this->last_response_sensor_ = sens; }
  void set_counters_update_interval(uint32_t ms) { this->counters_interval_ms_ = ms; }
  /// While the machine is off, heating up or rinsing (RR:30 != 0000), poll only RR:1A and
  /// RR:30, to find out whether polling disturbs the brew group's start-up. The counters
  /// are still read once each time the machine is found off (e.g. after the ESP boots).
  void set_quiet_while_busy(bool quiet) { this->quiet_while_busy_ = quiet; }
  /// Button pressed once per power-on when the machine is ready and shows no cup size /
  /// strength, e.g. "FA:0D" (large) and "FA:12" (strong). Empty: no default.
  void set_default_cup_size_command(const std::string &command) { this->default_size_command_ = command; }
  void set_default_strength_command(const std::string &command) { this->default_strength_command_ = command; }
#ifdef USE_JURA_F90_WEB_PAGE
  void set_web_page(web_server_base::WebServerBase *base, const uint8_t *data, size_t size) {
    this->web_server_base_ = base;
    this->web_page_ = new WebPageHandler(data, size);  // NOLINT: lives as long as the device
  }
#endif

  /// Queue a command such as "AN:01" or "FA:06". "\r\n" is appended automatically.
  /// These run before any background polling, and their reply goes to last_response.
  void send_command(const std::string &command);

  /// Show text on the 16-character display (DA:). It replaces the machine's own text
  /// ("BITTE WÄHLEN"), including in the menu.
  /// duration_ms == 0: keep it until clear_text().
  /// duration_ms > 0: show it for that long, then go back to the permanent text, if one
  /// is set, or to the machine's own text.
  /// Text is trimmed and upper-cased. Up to 16 characters are shown centred (unless
  /// centered is false); longer text scrolls. Umlauts are supported; ß becomes "SS".
  void show_text(const std::string &text, uint32_t duration_ms = 0, bool centered = true);
  /// Show a label and a bar graph filling the rest of the display, e.g. "TRESTER ███_____"
  /// for value 3 of max 8. duration_ms works as for show_text().
  void show_bar(const std::string &label, float value, float max, uint32_t duration_ms = 0);
  /// Show the 16 raw character codes first .. first+15 (0x20-0x5F only), to find out
  /// what the display draws for each byte. Stays until clear_text().
  void show_charset(uint8_t first);
  /// Remove any text and give the display back to the machine (DR:).
  void clear_text();
  /// Time between two scroll steps of text longer than 16 characters.
  void set_scroll_interval(uint32_t ms);

  // Register discovery. Results are written to the log.
  /// Stop (or resume) background polling of status and counters.
  void set_polling_paused(bool paused);
  /// Read RR:00-RR:FE and log every reply.
  void dump_registers();
  /// Read RR:00-RR:FE and log only registers that changed since the last dump or diff.
  void diff_registers();
  /// Read RT:00-RT:A0 and log every reply.
  void dump_counters();
  /// Repeat a command every 0.5 s and log each change. An empty command stops.
  void watch(const std::string &command);
  /// Write a note ("# ...") into the log.
  void log_note(const std::string &note);

 protected:
  enum class State : uint8_t { IDLE, SENDING, WAITING };
  enum class Source : uint8_t { SRC_NONE, SRC_USER, SRC_DISPLAY, SRC_DISCOVERY, SRC_POLL };
  enum class DumpKind : uint8_t { DUMP_NONE, DUMP_RR, DUMP_RR_DIFF, DUMP_RT };

  Source next_source_() const;
  void start_dump_(DumpKind kind);
  std::string discovery_command_();
  void handle_discovery_(const std::string &command, const std::string &response, bool ok);

  void poll_counters_();
  void poll_status_();
  void queue_poll_(const std::string &command);
  bool needs_counters_() const;
  bool quiet_now_() const { return this->quiet_while_busy_ && this->busy_; }
  void update_busy_();
  bool has_default_selection_() const {
    return !this->default_size_command_.empty() || !this->default_strength_command_.empty();
  }
  void apply_default_selection_(uint16_t rr74);

  void start_next_command_(Source source);
  void send_next_char_();
  void read_response_();
  void finish_command_();
  void handle_response_(const std::string &command, const std::string &response);
  void parse_counters_(const std::string &response);
  void parse_register_(const std::string &command, const std::string &response);

  void show_converted_(const std::string &converted, uint32_t duration_ms, bool centered);
  void display_(const std::string &converted, bool centered);
  void queue_display_(const std::string &command);
  void scroll_step_();
  std::string scroll_window_() const;
  uint32_t scroll_hold_steps_() const;
  void stop_scroll_();

  std::array<sensor::Sensor *, COUNTER_COUNT> counter_sensors_{};
  std::array<binary_sensor::BinarySensor *, FLAG_COUNT> flag_sensors_{};
  sensor::Sensor *grounds_percent_sensor_{nullptr};
  uint8_t grounds_capacity_{8};
  text_sensor::TextSensor *cup_size_sensor_{nullptr};
  text_sensor::TextSensor *strength_sensor_{nullptr};
  text_sensor::TextSensor *last_response_sensor_{nullptr};
  uint32_t counters_interval_ms_{60000};
  bool counters_polled_{false};
  bool quiet_while_busy_{false};
  bool busy_{false};       // off, heating up or rinsing; only meaningful with quiet_while_busy_
  bool power_known_{false};
  bool power_on_{false};
  bool counters_read_while_off_{false};  // the one counter read for this off period is done
  bool heated_{false};                   // RR:04 bit 10
  std::string default_size_command_;
  std::string default_strength_command_;
  bool default_applied_{false};          // done for this power-on
  uint16_t rr30_{0};       // last RR:30: 8000 heating, 9000 rinse prompt, B000 / 3000 rinsing
#ifdef USE_JURA_F90_WEB_PAGE
  web_server_base::WebServerBase *web_server_base_{nullptr};
  WebPageHandler *web_page_{nullptr};
#endif
  std::string permanent_text_;  // in the display's character set; empty if none
  bool permanent_centered_{true};

  uint32_t scroll_interval_ms_{500};
  bool scrolling_{false};
  std::string scroll_text_;  // text plus gap, shown in a loop
  size_t scroll_pos_{0};
  uint32_t scroll_hold_{0};
  // Statistics for one pass, logged at its end
  uint32_t scroll_steps_{0};
  uint32_t scroll_skipped_{0};
  uint32_t scroll_frame_ms_total_{0};
  uint32_t scroll_frames_{0};

  // User commands always run before background polls.
  std::deque<std::string> queue_;
  std::deque<std::string> poll_queue_;
  std::string display_command_;  // newest display update, sent between the two

  // Register discovery
  bool polling_paused_{false};
  DumpKind dump_kind_{DumpKind::DUMP_NONE};
  uint8_t dump_index_{0};
  uint16_t dump_changes_{0};
  uint16_t dump_failed_{0};
  std::array<uint16_t, 128> rr_values_{};
  std::array<bool, 128> rr_valid_{};
  bool rr_baseline_{false};
  std::string watch_command_;
  std::string watch_last_;
  bool watch_has_last_{false};
  bool watch_due_{false};
  bool current_is_watch_{false};  // the discovery command in flight is a watch, not a dump
  State state_{State::IDLE};

  std::string current_command_;
  Source current_source_{Source::SRC_NONE};
  uint32_t command_start_ms_{0};
  std::string tx_buffer_;
  size_t tx_index_{0};
  uint32_t last_char_sent_ms_{0};
  uint32_t last_finished_ms_{0};

  std::string rx_buffer_;
  uint8_t rx_char_{0};
  uint8_t rx_bit_{0};
  uint32_t wait_start_ms_{0};
};

}  // namespace jura_f90
}  // namespace esphome
