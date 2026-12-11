#include "jura_f90.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace jura_f90 {

static const char *const TAG = "jura_f90";

// The machine expects a pause between characters on the wire.
static const uint32_t CHAR_DELAY_MS = 8;
// Pause between two commands. Tested on hardware; shorter gaps were not tried.
static const uint32_t COMMAND_GAP_MS = 250;
// Register dumps run back to back; the capture sketch worked with even shorter gaps.
static const uint32_t DISCOVERY_GAP_MS = 20;
static const uint32_t WATCH_INTERVAL_MS = 500;
static const uint8_t RR_REGISTERS = 128;  // RR:00 .. RR:FE in steps of 2
static const uint8_t RT_PAGES = 11;       // RT:00 .. RT:A0 in steps of 0x10
static const uint32_t RESPONSE_TIMEOUT_MS = 2000;
static const size_t MAX_RESPONSE_LENGTH = 200;
static const size_t MAX_QUEUE_LENGTH = 16;
static const size_t DISPLAY_WIDTH = 16;
// Spaces between the end of scrolling text and its start coming round again.
static const size_t SCROLL_GAP = 4;
// Pause while the start of scrolling text is shown.
static const uint32_t SCROLL_HOLD_MS = 1500;

static const char *const COUNTERS_COMMAND = "RT:00";
static const char *const CUP_SETTINGS_COMMAND = "RR:74";
static const char *const POWER_COMMAND = "RR:1A";  // bit 4: on
static const char *const BUSY_COMMAND = "RR:30";   // 0000 when idle
static const char *const READY_COMMAND = "RR:04";  // bit 10: heated up

// Position of each RT:00 field, in hex characters of the reply (after "rt:").
struct CounterField {
  const char *name;
  uint8_t start;
  uint8_t length;
  // Lifetime counters never drop to 0, so a 0 is a bad read and is not published.
  bool skip_zero;
};
static const CounterField COUNTER_FIELDS[COUNTER_COUNT] = {
    {"Cups single", 3, 4, true},  {"Cups double", 7, 4, true},
    {"Cups small", 11, 4, true},  {"Cups medium", 15, 4, true},
    {"Cups large", 19, 4, true},  {"Descalings", 23, 4, true},
    {"Cups powder", 27, 4, true}, {"Rinses", 31, 4, true},
    {"Cleanings", 35, 4, true},   {"Brews since cleaning", 65, 2, false},
    {"Grounds container level", 61, 2, false},
};

// How each status flag is read from its RR: register (a 16-bit word).
struct FlagDef {
  const char *name;
  const char *command;
  bool equals;     // true: register == value; false: bit `value` is set
  uint16_t value;
};
static const FlagDef FLAG_DEFS[FLAG_COUNT] = {
    // Bit 4 only: other bits of RR:1A change briefly, e.g. while a cup size or
    // strength button is shown, which made an exact match read "off".
    {"Power", "RR:1A", false, 4},
    {"Tray missing", "RR:0E", true, 0x0400},
    {"Water low", "RR:DA", true, 0x0024},
    {"Refill beans", "RR:04", false, 2},
    {"Heated up", "RR:04", false, 10},
    {"Requires rinse now", "RR:30", true, 0x9000},
    {"Requires rinse later", "RR:04", false, 7},
    {"Lamps", "RR:66", false, 0},
};

// Each payload byte travels as four UART bytes. Every UART byte is 0xFF with
// two payload bits placed at bit 2 and bit 5, least significant pair first.
static void encode_char(uint8_t c, uint8_t out[4]) {
  for (uint8_t i = 0; i < 4; i++) {
    uint8_t b = 0xFF;
    if (!(c & (1 << (2 * i))))
      b &= ~(1 << 2);
    if (!(c & (1 << (2 * i + 1))))
      b &= ~(1 << 5);
    out[i] = b;
  }
}

// Logs and text sensors go to Home Assistant as UTF-8 strings. A raw byte >= 0x80 is
// not valid UTF-8 and makes the API client drop the connection, so escape it.
static std::string printable(const std::string &s) {
  std::string out;
  for (char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    if (c >= 0x20 && c < 0x7F) {
      out += ch;
    } else {
      char buf[5];
      snprintf(buf, sizeof(buf), "\\x%02X", c);
      out += buf;
    }
  }
  return out;
}

// Parses exactly `length` hex characters at `start`. Returns false on any non-hex character.
static bool parse_hex(const std::string &s, size_t start, size_t length, unsigned long &value) {
  if (start + length > s.size())
    return false;
  const std::string part = s.substr(start, length);
  if (!std::all_of(part.begin(), part.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); }))
    return false;
  value = strtoul(part.c_str(), nullptr, 16);
  return true;
}

// The reply must echo the command prefix in lower case ("RR:04" -> "rr:...").
// A desynced or garbled read would otherwise be parsed as a bogus value.
static bool echo_matches(const std::string &command, const std::string &response) {
  const size_t colon = command.find(':');
  if (colon == std::string::npos || response.size() <= colon)
    return false;
  for (size_t i = 0; i <= colon; i++) {
    if (std::tolower(static_cast<unsigned char>(response[i])) != std::tolower(static_cast<unsigned char>(command[i])))
      return false;
  }
  return true;
}

#ifdef USE_JURA_F90_WEB_PAGE
bool WebPageHandler::canHandle(AsyncWebServerRequest *request) const {
  if (request->method() != HTTP_GET)
    return false;
#ifdef USE_ESP32
  char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
  const auto url = request->url_to(url_buf);
  return url == "/" || url == "/simple";
#else
  // "/simple" is the same page; it shows a reduced view (see jura-f90.js).
  const auto &url = request->url();
  return url == ESPHOME_F("/") || url == ESPHOME_F("/simple");
#endif
}

void WebPageHandler::handleRequest(AsyncWebServerRequest *request) {
  AsyncWebServerResponse *response = request->beginResponse(200, ESPHOME_F("text/html"), this->data_, this->size_);
  response->addHeader(ESPHOME_F("Content-Encoding"), ESPHOME_F("gzip"));
  request->send(response);
}
#endif

void JuraF90::setup() {
#ifdef USE_JURA_F90_WEB_PAGE
  // Before web_server's setup (it runs after WiFi), so this handler comes first.
  if (this->web_server_base_ != nullptr)
    this->web_server_base_->add_handler(this->web_page_);
#endif
  if (this->needs_counters_())
    this->set_interval("counters", this->counters_interval_ms_, [this]() { this->poll_counters_(); });
}

void JuraF90::dump_config() {
  ESP_LOGCONFIG(TAG, "Jura F90:");
  LOG_UPDATE_INTERVAL(this);
  ESP_LOGCONFIG(TAG, "  Counters update interval: %ums", (unsigned) this->counters_interval_ms_);
  ESP_LOGCONFIG(TAG, "  Quiet while busy: %s", YESNO(this->quiet_while_busy_));
  if (!this->default_size_command_.empty() || !this->default_strength_command_.empty())
    ESP_LOGCONFIG(TAG, "  Default selection: %s %s", this->default_size_command_.c_str(),
                  this->default_strength_command_.c_str());
  for (uint8_t i = 0; i < COUNTER_COUNT; i++) {
    if (this->counter_sensors_[i] != nullptr)
      ESP_LOGCONFIG(TAG, "  Counter: %s", COUNTER_FIELDS[i].name);
  }
  for (uint8_t i = 0; i < FLAG_COUNT; i++) {
    if (this->flag_sensors_[i] != nullptr)
      ESP_LOGCONFIG(TAG, "  Status: %s (%s)", FLAG_DEFS[i].name, FLAG_DEFS[i].command);
  }
  if (this->grounds_percent_sensor_ != nullptr)
    ESP_LOGCONFIG(TAG, "  Grounds container capacity: %u", this->grounds_capacity_);
  ESP_LOGCONFIG(TAG, "  Scroll interval: %ums", (unsigned) this->scroll_interval_ms_);
  LOG_TEXT_SENSOR("  ", "Cup size", this->cup_size_sensor_);
  LOG_TEXT_SENSOR("  ", "Strength", this->strength_sensor_);
  LOG_TEXT_SENSOR("  ", "Last response", this->last_response_sensor_);
}

bool JuraF90::needs_counters_() const {
  if (this->grounds_percent_sensor_ != nullptr)
    return true;
  for (auto *s : this->counter_sensors_) {
    if (s != nullptr)
      return true;
  }
  return false;
}

void JuraF90::update() {
  this->poll_status_();
  // Read the counters once right after boot instead of waiting a full interval.
  if (!this->counters_polled_) {
    this->counters_polled_ = true;
    this->poll_counters_();
  }
}

void JuraF90::poll_counters_() {
  if (this->needs_counters_() && !this->quiet_now_())
    this->queue_poll_(COUNTERS_COMMAND);
}

void JuraF90::poll_status_() {
  if (this->quiet_while_busy_) {
    // These two tell when the machine is busy, so they are read even when quiet.
    this->queue_poll_(POWER_COMMAND);
    this->queue_poll_(BUSY_COMMAND);
    if (this->busy_)
      return;
  }
  for (uint8_t i = 0; i < FLAG_COUNT; i++) {
    if (this->flag_sensors_[i] != nullptr)
      this->queue_poll_(FLAG_DEFS[i].command);
  }
  if (this->cup_size_sensor_ != nullptr || this->strength_sensor_ != nullptr || this->has_default_selection_())
    this->queue_poll_(CUP_SETTINGS_COMMAND);
  if (this->has_default_selection_()) {
    // The default is only applied when the machine is on, heated up and not rinsing.
    this->queue_poll_(POWER_COMMAND);
    this->queue_poll_(BUSY_COMMAND);
    this->queue_poll_(READY_COMMAND);
  }
}

// Several sensors share one register, and a silent machine must not pile up polls.
void JuraF90::queue_poll_(const std::string &command) {
  if (this->polling_paused_)
    return;
  if (std::find(this->poll_queue_.begin(), this->poll_queue_.end(), command) != this->poll_queue_.end())
    return;
  if (this->poll_queue_.size() >= MAX_QUEUE_LENGTH)
    return;
  this->poll_queue_.push_back(command);
}

void JuraF90::send_command(const std::string &command) {
  if (this->queue_.size() >= MAX_QUEUE_LENGTH) {
    ESP_LOGW(TAG, "Command queue full, dropping '%s'", printable(command).c_str());
    return;
  }
  this->queue_.push_back(command);
}

// Display codes 0x20-0x5F: digits, A-Z and : ; < = > ? @ are ASCII, the rest of
// 0x20-0x2F differs (see docs/protocol.md), 0x5B-0x5F are bar-graph pieces. Other
// codes garble the display.
static const char CODE_UNDERSCORE = 0x21;
static const char CODE_BLOCK = 0x22;     // filled box
static const char CODE_AE = 0x23;        // Ä
static const char CODE_OE = 0x24;        // Ö
static const char CODE_UE = 0x25;        // Ü
static const char CODE_ASTERISK = 0x26;
static const char CODE_DOT_HIGH = 0x27;  // small raised square
static const char CODE_QUOTE_OPEN = 0x28;   // raised (
static const char CODE_QUOTE_CLOSE = 0x29;  // raised )
static const char CODE_DEGREE = 0x2A;
static const char CODE_PERCENT = 0x2F;

// Maps one ASCII character to its display code, or '?' if the display has none.
static char ascii_to_display(char c) {
  if (c >= 'a' && c <= 'z')
    return static_cast<char>(c - 'a' + 'A');  // no lower case on the display
  if ((c >= '0' && c <= '@') || (c >= 'A' && c <= 'Z') || c == ' ' || c == '+' || c == ',' || c == '-' || c == '.')
    return c;
  switch (c) {
    case '_': return CODE_UNDERSCORE;
    case '*': return CODE_ASTERISK;
    case '%': return CODE_PERCENT;
    case '(': case '`': return CODE_QUOTE_OPEN;
    case ')': case '\'': case '"': return CODE_QUOTE_CLOSE;
    default: return '?';  // ! # $ & / [ \ ] ^ { | } ~ and control characters
  }
}

// Converts UTF-8 text to display codes and trims it. Umlauts map to upper case
// (the display has no lower case) and ß to "SS"; a few symbols have their own codes.
// Anything else becomes '?'.
static std::string to_display_charset(const std::string &text) {
  std::string clean;
  for (size_t i = 0; i < text.size(); i++) {
    const auto c = static_cast<unsigned char>(text[i]);
    const auto next = [&](size_t n) -> unsigned char {
      return i + n < text.size() ? static_cast<unsigned char>(text[i + n]) : 0;
    };
    if (c < 0x20) {
      clean += ' ';  // control character
    } else if (c < 0x80) {
      clean += ascii_to_display(static_cast<char>(c));
    } else if (c == 0xC2 || c == 0xC3) {
      // U+0080-U+00FF
      const uint8_t latin1 = ((c & 0x03) << 6) | (next(1) & 0x3F);
      switch (latin1) {
        case 0xC4: case 0xE4: clean += CODE_AE; break;  // Ä ä
        case 0xD6: case 0xF6: clean += CODE_OE; break;  // Ö ö
        case 0xDC: case 0xFC: clean += CODE_UE; break;  // Ü ü
        case 0xDF: clean += "SS"; break;                // ß
        case 0xB0: clean += CODE_DEGREE; break;         // °
        case 0xB7: clean += CODE_DOT_HIGH; break;       // ·
        default: clean += '?'; break;
      }
      i++;
    } else if (c == 0xE2 && next(1) == 0x80 && (next(2) == 0x98 || next(2) == 0x9C || next(2) == 0x9A || next(2) == 0x9E)) {
      clean += CODE_QUOTE_OPEN;  // ‘ “ ‚ „
      i += 2;
    } else if (c == 0xE2 && next(1) == 0x80 && (next(2) == 0x99 || next(2) == 0x9D)) {
      clean += CODE_QUOTE_CLOSE;  // ’ ”
      i += 2;
    } else if (c == 0xE2 && next(1) == 0x96 && next(2) == 0x88) {
      clean += CODE_BLOCK;  // █
      i += 2;
    } else if (c >= 0xC0) {
      clean += '?';  // start of another multi-byte character
    }  // 0x80-0xBF: continuation byte, already counted
  }

  const size_t first = clean.find_first_not_of(' ');
  if (first == std::string::npos)
    return "";
  return clean.substr(first, clean.find_last_not_of(' ') - first + 1);
}

void JuraF90::show_text(const std::string &text, uint32_t duration_ms, bool centered) {
  this->show_converted_(to_display_charset(text), duration_ms, centered);
}

// "LABEL ███_____": full cells are the filled box, empty cells the underscore (a
// baseline). The bar takes the width left after the label and a space.
void JuraF90::show_bar(const std::string &label, float value, float max, uint32_t duration_ms) {
  std::string text = to_display_charset(label);
  if (text.size() > DISPLAY_WIDTH - 2)
    text.resize(DISPLAY_WIDTH - 2);
  if (!text.empty())
    text += ' ';
  const size_t cells = DISPLAY_WIDTH - text.size();
  size_t filled = 0;
  if (max > 0 && value > 0) {
    const float ratio = std::min(1.0f, value / max);
    filled = std::min(cells, static_cast<size_t>(ratio * cells + 0.5f));
  }
  text += std::string(filled, CODE_BLOCK);
  text += std::string(cells - filled, CODE_UNDERSCORE);
  this->show_converted_(text, duration_ms, false);
}

void JuraF90::show_converted_(const std::string &converted, uint32_t duration_ms, bool centered) {
  this->cancel_timeout("restore_text");
  this->display_(converted, centered);
  if (duration_ms == 0) {
    this->permanent_text_ = converted;
    this->permanent_centered_ = centered;
    return;
  }
  this->set_timeout("restore_text", duration_ms, [this]() {
    if (this->permanent_text_.empty()) {
      this->stop_scroll_();
      this->queue_display_("DR:");
    } else {
      this->display_(this->permanent_text_, this->permanent_centered_);
    }
  });
}

// Text that fits is shown once. Longer text scrolls in a loop: the 16-character window
// moves one position every scroll interval, with a pause whenever the start is shown.
void JuraF90::display_(const std::string &converted, bool centered) {
  this->stop_scroll_();
  if (converted.size() <= DISPLAY_WIDTH) {
    std::string padded = centered ? std::string((DISPLAY_WIDTH - converted.size()) / 2, ' ') + converted : converted;
    padded.resize(DISPLAY_WIDTH, ' ');
    this->queue_display_("DA:" + padded);
    return;
  }
  this->scroll_text_ = converted + std::string(SCROLL_GAP, ' ');
  this->scroll_pos_ = 0;
  this->scroll_hold_ = this->scroll_hold_steps_();
  this->scroll_steps_ = 0;
  this->scroll_skipped_ = 0;
  this->scroll_frame_ms_total_ = 0;
  this->scroll_frames_ = 0;
  this->scrolling_ = true;
  this->queue_display_("DA:" + this->scroll_window_());
  this->set_interval("scroll", this->scroll_interval_ms_, [this]() { this->scroll_step_(); });
}

void JuraF90::scroll_step_() {
  if (this->scroll_hold_ > 0) {
    this->scroll_hold_--;
    return;
  }
  this->scroll_pos_ = (this->scroll_pos_ + 1) % this->scroll_text_.size();
  this->scroll_steps_++;
  if (this->scroll_pos_ == 0) {
    // One full pass: report how well the link keeps up, then pause at the start again.
    ESP_LOGD(TAG, "Scroll at %ums: %u of %u steps skipped, one update takes ~%ums",
             (unsigned) this->scroll_interval_ms_, (unsigned) this->scroll_skipped_, (unsigned) this->scroll_steps_,
             (unsigned) (this->scroll_frames_ ? this->scroll_frame_ms_total_ / this->scroll_frames_ : 0));
    this->scroll_steps_ = 0;
    this->scroll_skipped_ = 0;
    this->scroll_frame_ms_total_ = 0;
    this->scroll_frames_ = 0;
    this->scroll_hold_ = this->scroll_hold_steps_();
  }
  this->queue_display_("DA:" + this->scroll_window_());
}

std::string JuraF90::scroll_window_() const {
  std::string window;
  for (size_t i = 0; i < DISPLAY_WIDTH; i++)
    window += this->scroll_text_[(this->scroll_pos_ + i) % this->scroll_text_.size()];
  return window;
}

uint32_t JuraF90::scroll_hold_steps_() const {
  return std::max<uint32_t>(1, SCROLL_HOLD_MS / std::max<uint32_t>(1, this->scroll_interval_ms_));
}

void JuraF90::stop_scroll_() {
  if (!this->scrolling_)
    return;
  this->cancel_interval("scroll");
  this->scrolling_ = false;
}

void JuraF90::set_scroll_interval(uint32_t ms) {
  this->scroll_interval_ms_ = std::max<uint32_t>(ms, 50);
  if (this->scrolling_) {
    this->cancel_interval("scroll");
    this->scroll_hold_ = this->scroll_hold_steps_();
    this->set_interval("scroll", this->scroll_interval_ms_, [this]() { this->scroll_step_(); });
  }
}

// Display updates share one slot instead of a queue: only the newest is sent, so a
// scroll that is faster than the UART skips steps instead of building up a backlog,
// and a clear can never be overtaken by an older update.
void JuraF90::queue_display_(const std::string &command) {
  if (!this->display_command_.empty() && this->scrolling_)
    this->scroll_skipped_++;
  this->display_command_ = command;
}

void JuraF90::show_charset(uint8_t first) {
  // Only 0x20-0x5F are characters; the codes below and above garble the display.
  first = std::max<uint8_t>(0x20, std::min<uint8_t>(first, 0x50));
  std::string chars;
  for (unsigned c = first; c < first + DISPLAY_WIDTH; c++)
    chars += static_cast<char>(c);
  ESP_LOGI(TAG, "Showing characters 0x%02X-0x%02X", first, first + 15);
  this->stop_scroll_();
  this->queue_display_("DA:" + chars);
}

void JuraF90::clear_text() {
  this->cancel_timeout("restore_text");
  this->stop_scroll_();
  this->permanent_text_.clear();
  this->queue_display_("DR:");
}

// User commands first, then the display, then register discovery, then background polls.
JuraF90::Source JuraF90::next_source_() const {
  if (!this->queue_.empty())
    return Source::SRC_USER;
  if (!this->display_command_.empty())
    return Source::SRC_DISPLAY;
  if (this->dump_kind_ != DumpKind::DUMP_NONE || (this->watch_due_ && !this->watch_command_.empty()))
    return Source::SRC_DISCOVERY;
  if (!this->poll_queue_.empty())
    return Source::SRC_POLL;
  return Source::SRC_NONE;
}

void JuraF90::loop() {
  switch (this->state_) {
    case State::IDLE: {
      const Source next = this->next_source_();
      const uint32_t gap = next == Source::SRC_DISCOVERY ? DISCOVERY_GAP_MS : COMMAND_GAP_MS;
      if (next != Source::SRC_NONE && millis() - this->last_finished_ms_ >= gap)
        this->start_next_command_(next);
      break;
    }
    case State::SENDING:
      this->send_next_char_();
      break;
    case State::WAITING:
      this->read_response_();
      break;
  }
}

void JuraF90::start_next_command_(Source source) {
  this->current_source_ = source;
  switch (source) {
    case Source::SRC_USER:
      this->current_command_ = this->queue_.front();
      this->queue_.pop_front();
      break;
    case Source::SRC_DISPLAY:
      this->current_command_ = this->display_command_;
      this->display_command_.clear();
      break;
    case Source::SRC_DISCOVERY:
      this->current_command_ = this->discovery_command_();
      break;
    default:
      this->current_command_ = this->poll_queue_.front();
      this->poll_queue_.pop_front();
      break;
  }
  this->command_start_ms_ = millis();

  // Drop anything the machine sent unprompted.
  uint8_t discard;
  while (this->available())
    this->read_byte(&discard);

  this->tx_buffer_ = this->current_command_ + "\r\n";
  this->tx_index_ = 0;
  this->last_char_sent_ms_ = millis() - CHAR_DELAY_MS;
  this->state_ = State::SENDING;
  ESP_LOGV(TAG, "TX '%s'", printable(this->current_command_).c_str());
}

void JuraF90::send_next_char_() {
  const uint32_t now = millis();
  if (now - this->last_char_sent_ms_ < CHAR_DELAY_MS)
    return;

  uint8_t encoded[4];
  encode_char(static_cast<uint8_t>(this->tx_buffer_[this->tx_index_]), encoded);
  this->write_array(encoded, sizeof(encoded));
  this->last_char_sent_ms_ = now;
  this->tx_index_++;

  if (this->tx_index_ >= this->tx_buffer_.size()) {
    this->rx_buffer_.clear();
    this->rx_char_ = 0;
    this->rx_bit_ = 0;
    this->wait_start_ms_ = now;
    this->state_ = State::WAITING;
  }
}

void JuraF90::read_response_() {
  uint8_t b;
  while (this->available() && this->read_byte(&b)) {
    if (b & (1 << 2))
      this->rx_char_ |= (1 << this->rx_bit_);
    if (b & (1 << 5))
      this->rx_char_ |= (1 << (this->rx_bit_ + 1));
    this->rx_bit_ += 2;

    if (this->rx_bit_ < 8)
      continue;

    this->rx_buffer_ += static_cast<char>(this->rx_char_);
    this->rx_char_ = 0;
    this->rx_bit_ = 0;

    const size_t len = this->rx_buffer_.size();
    if (len >= 2 && this->rx_buffer_[len - 2] == '\r' && this->rx_buffer_[len - 1] == '\n') {
      this->rx_buffer_.resize(len - 2);
      ESP_LOGV(TAG, "RX '%s'", this->rx_buffer_.c_str());
      this->handle_response_(this->current_command_, this->rx_buffer_);
      this->finish_command_();
      return;
    }
    if (len > MAX_RESPONSE_LENGTH) {
      ESP_LOGW(TAG, "Response to '%s' too long, discarding", printable(this->current_command_).c_str());
      if (this->current_source_ == Source::SRC_DISCOVERY)
        this->handle_discovery_(this->current_command_, "", false);
      this->finish_command_();
      return;
    }
  }

  if (millis() - this->wait_start_ms_ > RESPONSE_TIMEOUT_MS) {
    ESP_LOGW(TAG, "No response to '%s'", printable(this->current_command_).c_str());
    if (this->current_source_ == Source::SRC_USER && this->last_response_sensor_ != nullptr)
      this->last_response_sensor_->publish_state(printable(this->current_command_) + " -> (no response)");
    if (this->current_source_ == Source::SRC_DISCOVERY)
      this->handle_discovery_(this->current_command_, "", false);
    this->finish_command_();
  }
}

void JuraF90::finish_command_() {
  // A button press usually changes the machine state: read it back soon.
  if (this->current_source_ == Source::SRC_USER)
    this->poll_status_();
  if (this->current_source_ == Source::SRC_DISPLAY && this->scrolling_) {
    this->scroll_frame_ms_total_ += millis() - this->command_start_ms_ + COMMAND_GAP_MS;
    this->scroll_frames_++;
  }
  this->current_command_.clear();
  this->current_source_ = Source::SRC_NONE;
  this->last_finished_ms_ = millis();
  this->state_ = State::IDLE;
}

void JuraF90::handle_response_(const std::string &command, const std::string &response) {
  if (this->current_source_ == Source::SRC_DISCOVERY)
    this->handle_discovery_(command, response, true);
  if (this->current_source_ == Source::SRC_USER) {
    ESP_LOGD(TAG, "'%s' -> '%s'", printable(command).c_str(), printable(response).c_str());
    if (this->last_response_sensor_ != nullptr)
      this->last_response_sensor_->publish_state(printable(command) + " -> " + printable(response));
  }

  // Only reads are parsed. Buttons and display commands answer "ok:", not an echo.
  const bool is_counters = command == COUNTERS_COMMAND;
  const bool is_register = command.rfind("RR:", 0) == 0;
  if (!is_counters && !is_register)
    return;
  if (!echo_matches(command, response)) {
    ESP_LOGW(TAG, "Unexpected response '%s' to '%s', discarding", printable(response).c_str(), printable(command).c_str());
    return;
  }

  if (is_counters)
    this->parse_counters_(response);
  else
    this->parse_register_(command, response);
}

// RT:00 answers "rt:" followed by 64 hex characters (32 bytes).
void JuraF90::parse_counters_(const std::string &response) {
  // Parse everything first so a corrupted reply publishes nothing.
  std::array<unsigned long, COUNTER_COUNT> values{};
  for (uint8_t i = 0; i < COUNTER_COUNT; i++) {
    const auto &field = COUNTER_FIELDS[i];
    if (!parse_hex(response, field.start, field.length, values[i])) {
      ESP_LOGW(TAG, "RT response invalid at %s: '%s'", field.name, printable(response).c_str());
      return;
    }
  }

  for (uint8_t i = 0; i < COUNTER_COUNT; i++) {
    auto *sens = this->counter_sensors_[i];
    if (sens == nullptr)
      continue;
    if (COUNTER_FIELDS[i].skip_zero && values[i] == 0) {
      ESP_LOGW(TAG, "%s read as 0, ignoring", COUNTER_FIELDS[i].name);
      continue;
    }
    sens->publish_state(static_cast<float>(values[i]));
  }

  if (this->grounds_percent_sensor_ != nullptr && this->grounds_capacity_ > 0) {
    const float level = static_cast<float>(values[COUNTER_GROUNDS_CONTAINER_LEVEL]);
    this->grounds_percent_sensor_->publish_state(std::min(100.0f, level * 100.0f / this->grounds_capacity_));
  }
}

// RR:xx answers "rr:" followed by one 16-bit word in hex.
void JuraF90::parse_register_(const std::string &command, const std::string &response) {
  unsigned long value;
  if (!parse_hex(response, 3, 4, value)) {
    ESP_LOGW(TAG, "Invalid register response '%s' to '%s'", printable(response).c_str(), printable(command).c_str());
    return;
  }

  for (uint8_t i = 0; i < FLAG_COUNT; i++) {
    const auto &def = FLAG_DEFS[i];
    auto *sens = this->flag_sensors_[i];
    if (sens == nullptr || command != def.command)
      continue;
    sens->publish_state(def.equals ? value == def.value : ((value >> def.value) & 1) != 0);
  }

  if (command == POWER_COMMAND) {
    this->power_known_ = true;
    this->power_on_ = (value >> 4) & 1;
    this->update_busy_();
  } else if (command == BUSY_COMMAND) {
    this->rr30_ = value;
    this->update_busy_();
  } else if (command == READY_COMMAND) {
    this->heated_ = (value >> 10) & 1;
  }
  if (!this->power_on_) {
    this->default_applied_ = false;  // apply it again after the next power-on
    this->heated_ = false;           // and only once RR:04 says so again
  }

  // RR:74 one-hot encodes the selection that START will brew.
  if (command == CUP_SETTINGS_COMMAND) {
    if (this->cup_size_sensor_ != nullptr) {
      const char *size = (value & (1 << 3)) ? "Small" : (value & (1 << 2)) ? "Medium" : (value & (1 << 1)) ? "Large" : "";
      this->cup_size_sensor_->publish_state(size);
    }
    if (this->strength_sensor_ != nullptr) {
      const char *strength =
          (value & (1 << 5)) ? "Mild" : (value & (1 << 6)) ? "Normal" : (value & (1 << 7)) ? "Strong" : "";
      this->strength_sensor_->publish_state(strength);
    }
    // Background polls only: a register dump must not press buttons.
    if (this->current_source_ == Source::SRC_POLL)
      this->apply_default_selection_(value);
  }
}

// Once per power-on: when the machine is ready and nothing is selected, press the
// default cup size and strength. Once only, so a button that does not take effect is not
// pressed again and again, and a selection made on the machine later is left alone.
void JuraF90::apply_default_selection_(uint16_t rr74) {
  if (!this->has_default_selection_() || this->default_applied_)
    return;
  if (!this->power_known_ || !this->power_on_ || !this->heated_ || this->rr30_ != 0)
    return;
  this->default_applied_ = true;
  const bool size_set = rr74 & 0b00001110;      // bits 1-3: large, medium, small
  const bool strength_set = rr74 & 0b11100000;  // bits 5-7: mild, normal, strong
  if (!size_set && !this->default_size_command_.empty()) {
    ESP_LOGI(TAG, "No cup size selected: pressing the default (%s)", this->default_size_command_.c_str());
    this->send_command(this->default_size_command_);
  }
  if (!strength_set && !this->default_strength_command_.empty()) {
    ESP_LOGI(TAG, "No strength selected: pressing the default (%s)", this->default_strength_command_.c_str());
    this->send_command(this->default_strength_command_);
  }
}

void JuraF90::update_busy_() {
  if (!this->quiet_while_busy_ || !this->power_known_)
    return;
  const bool busy = !this->power_on_ || this->rr30_ != 0;
  if (busy != this->busy_) {
    this->busy_ = busy;
    if (busy) {
      // Drop status and counter reads that are already queued.
      this->poll_queue_.clear();
      ESP_LOGI(TAG, "Machine %s (RR:30 %04X): polling only RR:1A and RR:30", this->power_on_ ? "busy" : "off",
               this->rr30_);
    } else {
      ESP_LOGI(TAG, "Machine idle: polling everything again");
      this->poll_status_();
      this->poll_counters_();
    }
  }

  // The counters can't change while the machine is off, so read them once each time it
  // is found off: after the ESP boots (it is powered by the machine, so that is the
  // only read until the machine is switched on) and after it was switched off, to
  // catch the last brews and the power-off rinse.
  if (this->power_on_) {
    this->counters_read_while_off_ = false;
  } else if (this->rr30_ == 0 && !this->counters_read_while_off_ && this->needs_counters_()) {
    this->counters_read_while_off_ = true;
    this->queue_poll_(COUNTERS_COMMAND);
  }
}

// ---------------------------------------------------------------------------
// Register discovery. Results go to the log, in the same format as the
// tools/jura-console sketch, so a session can be saved with `esphome logs`.
// ---------------------------------------------------------------------------

void JuraF90::set_polling_paused(bool paused) {
  this->polling_paused_ = paused;
  if (paused)
    this->poll_queue_.clear();
  ESP_LOGI(TAG, "## polling %s", paused ? "paused" : "resumed");
}

void JuraF90::log_note(const std::string &note) {
  if (!note.empty())
    ESP_LOGI(TAG, "# %s", printable(note).c_str());
}

void JuraF90::dump_registers() { this->start_dump_(DumpKind::DUMP_RR); }
void JuraF90::dump_counters() { this->start_dump_(DumpKind::DUMP_RT); }

void JuraF90::diff_registers() {
  if (!this->rr_baseline_) {
    ESP_LOGI(TAG, "## no earlier dump, reading one first; run diff again after the change");
    this->start_dump_(DumpKind::DUMP_RR);
    return;
  }
  this->start_dump_(DumpKind::DUMP_RR_DIFF);
}

void JuraF90::start_dump_(DumpKind kind) {
  if (this->dump_kind_ != DumpKind::DUMP_NONE) {
    ESP_LOGW(TAG, "## a dump is already running");
    return;
  }
  this->dump_kind_ = kind;
  this->dump_index_ = 0;
  this->dump_changes_ = 0;
  this->dump_failed_ = 0;
  ESP_LOGI(TAG, "## %s", kind == DumpKind::DUMP_RT       ? "dump RT:00-RT:A0"
                         : kind == DumpKind::DUMP_RR_DIFF ? "diff RR:00-RR:FE"
                                                     : "dump RR:00-RR:FE");
}

void JuraF90::watch(const std::string &command) {
  std::string cmd = command;
  for (auto &c : cmd)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  const size_t first = cmd.find_first_not_of(' ');
  cmd = first == std::string::npos ? "" : cmd.substr(first, cmd.find_last_not_of(' ') - first + 1);

  this->cancel_interval("watch");
  this->watch_due_ = false;
  this->watch_has_last_ = false;
  this->watch_command_ = cmd;
  if (cmd.empty()) {
    ESP_LOGI(TAG, "## watch stopped");
    return;
  }
  ESP_LOGI(TAG, "## watching %s", printable(cmd).c_str());
  this->watch_due_ = true;
  this->set_interval("watch", WATCH_INTERVAL_MS, [this]() { this->watch_due_ = true; });
}

std::string JuraF90::discovery_command_() {
  this->current_is_watch_ = this->dump_kind_ == DumpKind::DUMP_NONE;
  char cmd[8];
  switch (this->dump_kind_) {
    case DumpKind::DUMP_RR:
    case DumpKind::DUMP_RR_DIFF:
      snprintf(cmd, sizeof(cmd), "RR:%02X", this->dump_index_ * 2);
      return cmd;
    case DumpKind::DUMP_RT:
      snprintf(cmd, sizeof(cmd), "RT:%02X", this->dump_index_ * 0x10);
      return cmd;
    default:
      this->watch_due_ = false;
      return this->watch_command_;
  }
}

void JuraF90::handle_discovery_(const std::string &command, const std::string &response, bool ok) {
  const std::string shown = ok ? printable(response) : "(no reply)";

  if (this->current_is_watch_) {
    if (!this->watch_has_last_ || shown != this->watch_last_)
      ESP_LOGI(TAG, "%s -> %s", printable(command).c_str(), shown.c_str());
    this->watch_last_ = shown;
    this->watch_has_last_ = true;
    return;
  }

  if (!ok)
    this->dump_failed_++;
  if (this->dump_kind_ == DumpKind::DUMP_RT) {
    ESP_LOGI(TAG, "%s -> %s", command.c_str(), shown.c_str());
  } else {
    const uint8_t i = this->dump_index_;
    unsigned long value = 0;
    const bool valid = ok && echo_matches(command, response) && parse_hex(response, 3, 4, value);
    if (this->dump_kind_ == DumpKind::DUMP_RR) {
      ESP_LOGI(TAG, "%s -> %s", command.c_str(), shown.c_str());
    } else if (valid && this->rr_valid_[i] && value != this->rr_values_[i]) {
      this->dump_changes_++;
      const uint16_t flipped = value ^ this->rr_values_[i];
      std::string bits;
      for (int b = 15; b >= 0; b--) {
        if (flipped & (1 << b))
          bits += " " + std::to_string(b) + ((value & (1 << b)) ? "+" : "-");
      }
      ESP_LOGI(TAG, "%s  %04X -> %04X  bits%s", command.c_str(), this->rr_values_[i], (unsigned) value, bits.c_str());
    }
    if (valid) {
      this->rr_values_[i] = static_cast<uint16_t>(value);
      this->rr_valid_[i] = true;
    }
  }

  this->dump_index_++;
  const uint8_t total = this->dump_kind_ == DumpKind::DUMP_RT ? RT_PAGES : RR_REGISTERS;
  if (this->dump_index_ < total)
    return;
  if (this->dump_kind_ == DumpKind::DUMP_RR_DIFF)
    ESP_LOGI(TAG, "## %u registers changed", (unsigned) this->dump_changes_);
  if (this->dump_failed_ > 0)
    ESP_LOGW(TAG, "## %u commands got no reply", (unsigned) this->dump_failed_);
  ESP_LOGI(TAG, "## done");
  if (this->dump_kind_ != DumpKind::DUMP_RT)
    this->rr_baseline_ = true;
  this->dump_kind_ = DumpKind::DUMP_NONE;
}

}  // namespace jura_f90
}  // namespace esphome
