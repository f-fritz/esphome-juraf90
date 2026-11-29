#include "jura_f90.h"

#include <cstdlib>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace jura_f90 {

static const char *const TAG = "jura_f90";

// The machine expects a pause between characters on the wire.
static const uint32_t CHAR_DELAY_MS = 8;
static const uint32_t RESPONSE_TIMEOUT_MS = 2000;
static const size_t MAX_RESPONSE_LENGTH = 200;
static const size_t MAX_QUEUE_LENGTH = 16;

static const char *const COUNTER_NAMES[COUNTER_COUNT] = {
    "Cups single", "Cups double", "Cups small", "Cups medium", "Cups large",
    "Descalings",  "Cups powder", "Rinses",     "Cleanings",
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

void JuraF90::setup() {}

void JuraF90::dump_config() {
  ESP_LOGCONFIG(TAG, "Jura F90:");
  LOG_UPDATE_INTERVAL(this);
  for (uint8_t i = 0; i < COUNTER_COUNT; i++) {
    if (this->counter_sensors_[i] != nullptr)
      ESP_LOGCONFIG(TAG, "  Counter: %s", COUNTER_NAMES[i]);
  }
  LOG_TEXT_SENSOR("  ", "Last response", this->last_response_sensor_);
}

void JuraF90::update() {
  bool any_counter = false;
  for (auto *s : this->counter_sensors_)
    any_counter |= (s != nullptr);
  if (!any_counter)
    return;

  // Don't pile up polls if the machine is not answering.
  for (const auto &cmd : this->queue_) {
    if (cmd == "RT:0000")
      return;
  }
  this->send_command("RT:0000");
}

void JuraF90::send_command(const std::string &command) {
  if (this->queue_.size() >= MAX_QUEUE_LENGTH) {
    ESP_LOGW(TAG, "Command queue full, dropping '%s'", command.c_str());
    return;
  }
  this->queue_.push_back(command);
}

void JuraF90::loop() {
  switch (this->state_) {
    case State::IDLE:
      if (!this->queue_.empty())
        this->start_next_command_();
      break;
    case State::SENDING:
      this->send_next_char_();
      break;
    case State::WAITING:
      this->read_response_();
      break;
  }
}

void JuraF90::start_next_command_() {
  this->current_command_ = this->queue_.front();
  this->queue_.pop_front();

  // Drop anything the machine sent unprompted.
  uint8_t discard;
  while (this->available())
    this->read_byte(&discard);

  this->tx_buffer_ = this->current_command_ + "\r\n";
  this->tx_index_ = 0;
  this->last_char_sent_ms_ = millis() - CHAR_DELAY_MS;
  this->state_ = State::SENDING;
  ESP_LOGD(TAG, "TX '%s'", this->current_command_.c_str());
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
      ESP_LOGD(TAG, "RX '%s'", this->rx_buffer_.c_str());
      this->handle_response_(this->current_command_, this->rx_buffer_);
      this->finish_command_();
      return;
    }
    if (len > MAX_RESPONSE_LENGTH) {
      ESP_LOGW(TAG, "Response to '%s' too long, discarding", this->current_command_.c_str());
      this->finish_command_();
      return;
    }
  }

  if (millis() - this->wait_start_ms_ > RESPONSE_TIMEOUT_MS) {
    ESP_LOGW(TAG, "No response to '%s'", this->current_command_.c_str());
    this->finish_command_();
  }
}

void JuraF90::finish_command_() {
  this->current_command_.clear();
  this->state_ = State::IDLE;
}

void JuraF90::handle_response_(const std::string &command, const std::string &response) {
  if (this->last_response_sensor_ != nullptr)
    this->last_response_sensor_->publish_state(command + " -> " + response);

  if (response.rfind("rt:", 0) == 0)
    this->parse_counters_(response);
}

// RT:0000 answers "rt:" followed by 16-bit hex words. The first nine words are
// the counters, in the order of the Counter enum.
void JuraF90::parse_counters_(const std::string &response) {
  static const size_t PREFIX = 3;
  static const size_t WORD = 4;
  if (response.size() < PREFIX + WORD * COUNTER_COUNT) {
    ESP_LOGW(TAG, "RT response too short (%u chars)", (unsigned) response.size());
    return;
  }

  // Parse everything first so a corrupted reply publishes nothing.
  std::array<unsigned long, COUNTER_COUNT> values{};
  for (uint8_t i = 0; i < COUNTER_COUNT; i++) {
    const std::string word = response.substr(PREFIX + WORD * i, WORD);
    char *end = nullptr;
    values[i] = strtoul(word.c_str(), &end, 16);
    if (end != word.c_str() + WORD) {
      ESP_LOGW(TAG, "RT response has invalid hex '%s'", word.c_str());
      return;
    }
  }

  for (uint8_t i = 0; i < COUNTER_COUNT; i++) {
    if (this->counter_sensors_[i] != nullptr)
      this->counter_sensors_[i]->publish_state(static_cast<float>(values[i]));
  }
}

}  // namespace jura_f90
}  // namespace esphome
