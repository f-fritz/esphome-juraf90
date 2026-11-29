/*
  Jura console: talk to a Jura coffee machine from a serial terminal.

  A development tool for finding out what the machine's registers mean. Flash it
  to a spare ESP8266 (or ESP32) wired to the service port, open a serial terminal
  at 115200 baud and type "help". See README.md next to this file.

  No libraries needed beyond the board package.
*/

#include <Arduino.h>

// ============================ Settings ============================
// Wiring to the machine's service port (through a level shifter).
#if defined(ARDUINO_ARCH_ESP8266)
#include <SoftwareSerial.h>
static const uint8_t JURA_RX_PIN = D2;  // machine TX -> ESP RX
static const uint8_t JURA_TX_PIN = D1;  // machine RX -> ESP TX
#elif defined(ARDUINO_ARCH_ESP32)
static const uint8_t JURA_RX_PIN = 16;
static const uint8_t JURA_TX_PIN = 17;
#else
#error "This sketch supports ESP8266 and ESP32 boards."
#endif

static const uint32_t CONSOLE_BAUD = 115200;  // your serial terminal
static const uint32_t JURA_BAUD = 9600;
static const uint32_t CHAR_DELAY_MS = 8;       // pause between characters sent
static const uint32_t REPLY_TIMEOUT_MS = 2000;
static const uint32_t WATCH_INTERVAL_MS = 500;
// ==================================================================

#if defined(ARDUINO_ARCH_ESP8266)
SoftwareSerial jura(JURA_RX_PIN, JURA_TX_PIN);
static void jura_begin() { jura.begin(JURA_BAUD); }
#else
HardwareSerial jura(1);
static void jura_begin() { jura.begin(JURA_BAUD, SERIAL_8N1, JURA_RX_PIN, JURA_TX_PIN); }
#endif

// ---------------------------------------------------------------------------
// Protocol: every character travels as four UART bytes. Each byte is 0xFF with
// two payload bits at bit 2 and bit 5, least significant pair first. See
// docs/protocol.md.
// ---------------------------------------------------------------------------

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

// Collects UART bytes into characters. feed() returns true when a character is done.
struct Decoder {
  uint8_t ch = 0;
  uint8_t pairs = 0;
  bool feed(uint8_t b, char &out) {
    ch |= ((b >> 2) & 1) << (2 * pairs);
    ch |= ((b >> 5) & 1) << (2 * pairs + 1);
    if (++pairs < 4)
      return false;
    out = static_cast<char>(ch);
    ch = 0;
    pairs = 0;
    return true;
  }
};

static void send_line(const String &cmd) {
  const String line = cmd + "\r\n";
  for (unsigned i = 0; i < line.length(); i++) {
    uint8_t encoded[4];
    encode_char(static_cast<uint8_t>(line[i]), encoded);
    jura.write(encoded, sizeof(encoded));
    delay(CHAR_DELAY_MS);
  }
}

// Reads one reply line, without CRLF. Returns false on timeout or overlong reply.
static bool receive_line(String &reply) {
  reply = "";
  Decoder decoder;
  const uint32_t start = millis();
  while (millis() - start < REPLY_TIMEOUT_MS) {
    if (!jura.available()) {
      yield();
      continue;
    }
    char c;
    if (!decoder.feed(jura.read(), c))
      continue;
    if (c == '\n' && reply.endsWith("\r")) {
      reply.remove(reply.length() - 1);
      return true;
    }
    if (reply.length() >= 200)
      return false;
    reply += c;
  }
  return false;
}

// Sends a command and waits for its reply.
static bool transact(const String &cmd, String &reply) {
  while (jura.available())
    jura.read();  // drop anything stale
  send_line(cmd);
  return receive_line(reply);
}

// ---------------------------------------------------------------------------
// Output helpers
// ---------------------------------------------------------------------------

static void print_uptime() {
  const uint32_t s = millis() / 1000;
  char buf[12];
  snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", (unsigned long) (s / 3600), (unsigned long) (s / 60 % 60),
           (unsigned long) (s % 60));
  Serial.print(buf);
}

// Prints the reply with non-printable characters as \xNN.
static void print_reply(const String &reply) {
  for (unsigned i = 0; i < reply.length(); i++) {
    const uint8_t c = reply[i];
    if (c >= 0x20 && c < 0x7F) {
      Serial.write(c);
    } else {
      char buf[5];
      snprintf(buf, sizeof(buf), "\\x%02X", c);
      Serial.print(buf);
    }
  }
}

// One line per command: "RR:04 -> rr:0010"
static bool run(const String &cmd, String &reply) {
  const bool ok = transact(cmd, reply);
  Serial.print(cmd);
  Serial.print(" -> ");
  if (ok)
    print_reply(reply);
  else
    Serial.print("(no reply)");
  Serial.println();
  return ok;
}

static bool parse_word(const String &reply, uint16_t &value) {
  // "rr:XXXX"
  if (reply.length() < 7)
    return false;
  char *end = nullptr;
  const String hex = reply.substring(3, 7);
  value = strtoul(hex.c_str(), &end, 16);
  return end == hex.c_str() + 4;
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

// Last RR: dump, for "diff".
static uint16_t rr_values[128];
static bool rr_valid[128];
static bool rr_dumped = false;

static void dump_rr(bool only_changes) {
  Serial.print(only_changes ? "## diff RR:00-RR:FE at " : "## dump RR:00-RR:FE at ");
  print_uptime();
  Serial.println();

  unsigned changes = 0;
  for (int i = 0; i < 128; i++) {
    char cmd[6];
    snprintf(cmd, sizeof(cmd), "RR:%02X", i * 2);
    String reply;
    uint16_t value = 0;
    const bool ok = transact(cmd, reply) && parse_word(reply, value);

    if (!only_changes) {
      Serial.print(cmd);
      Serial.print(" -> ");
      if (ok)
        print_reply(reply);
      else
        Serial.print("(no reply)");
      Serial.println();
    } else if (ok && rr_valid[i] && value != rr_values[i]) {
      changes++;
      char line[80];
      snprintf(line, sizeof(line), "%s  %04X -> %04X  bits", cmd, rr_values[i], value);
      Serial.print(line);
      const uint16_t flipped = value ^ rr_values[i];
      for (int b = 15; b >= 0; b--) {
        if (flipped & (1 << b)) {
          Serial.print(' ');
          Serial.print(b);
          Serial.print((value & (1 << b)) ? "+" : "-");
        }
      }
      Serial.println();
    }

    if (ok) {
      rr_values[i] = value;
      rr_valid[i] = true;
    }
    yield();
  }
  if (only_changes) {
    Serial.print("## ");
    Serial.print(changes);
    Serial.println(" registers changed");
  }
  rr_dumped = true;
}

static void dump_rt() {
  Serial.print("## dump RT:00-RT:A0 at ");
  print_uptime();
  Serial.println();
  for (int i = 0; i <= 0xA0; i += 0x10) {
    char cmd[6];
    snprintf(cmd, sizeof(cmd), "RT:%02X", i);
    String reply;
    run(cmd, reply);
    yield();
  }
}

// Polls one command and prints the reply whenever it changes, until Enter is pressed.
static void watch(const String &cmd) {
  Serial.print("## watching ");
  Serial.print(cmd);
  Serial.println(" (press Enter to stop)");
  // Drop the rest of the line that started us (often "\n" after "\r").
  delay(50);
  while (Serial.available())
    Serial.read();
  String last;
  bool first = true;
  while (!Serial.available()) {
    String reply;
    const bool ok = transact(cmd, reply);
    if (!ok)
      reply = "(no reply)";
    if (first || reply != last) {
      print_uptime();
      Serial.print("  ");
      Serial.print(cmd);
      Serial.print(" -> ");
      print_reply(reply);
      Serial.println();
      last = reply;
      first = false;
    }
    const uint32_t start = millis();
    while (millis() - start < WATCH_INTERVAL_MS && !Serial.available())
      yield();
  }
  while (Serial.available())
    Serial.read();
  Serial.println("## stopped");
}

static void raw_listen(uint32_t ms) {
  Serial.print("## raw bytes for ");
  Serial.print(ms);
  Serial.println(" ms");
  uint32_t start = millis();
  while (millis() - start < ms) {
    if (jura.available()) {
      char buf[6];
      snprintf(buf, sizeof(buf), "%02X ", jura.read());
      Serial.print(buf);
      start = millis();  // keep listening while data flows
    }
    yield();
  }
  Serial.println();
  Serial.println("## end");
}

static void help() {
  Serial.println();
  Serial.println("Jura console. Commands:");
  Serial.println("  <command>      send it, e.g. RR:04, RT:00, TY:, AN:01, FA:06");
  Serial.println("  dump rr        read all registers RR:00-RR:FE");
  Serial.println("  dump rt        read all pages RT:00-RT:A0");
  Serial.println("  diff           read RR:00-RR:FE again, show only what changed");
  Serial.println("  watch <cmd>    repeat a command, print each change (Enter stops)");
  Serial.println("  raw <ms>       print raw bytes the machine sends, undecoded");
  Serial.println("  # <note>       write a note into the output, e.g. # tray removed");
  Serial.println("  help           this list");
  Serial.println();
}

static void handle_line(String line) {
  line.trim();
  if (line.length() == 0)
    return;

  if (line[0] == '#') {
    Serial.print("# ");
    print_uptime();
    Serial.print("  ");
    line.remove(0, 1);
    line.trim();
    Serial.println(line);
    return;
  }

  String lower = line;
  lower.toLowerCase();
  if (lower == "help" || lower == "?") {
    help();
  } else if (lower == "dump rr") {
    dump_rr(false);
  } else if (lower == "dump rt") {
    dump_rt();
  } else if (lower == "diff") {
    if (!rr_dumped)
      Serial.println("## no earlier dump, reading one first; run diff again after the change");
    dump_rr(rr_dumped);
  } else if (lower.startsWith("watch ")) {
    String cmd = line.substring(6);
    cmd.trim();
    cmd.toUpperCase();
    watch(cmd);
  } else if (lower.startsWith("raw")) {
    const long ms = line.substring(3).toInt();
    raw_listen(ms > 0 ? ms : 3000);
  } else {
    line.toUpperCase();
    String reply;
    run(line, reply);
  }
}

void setup() {
  Serial.begin(CONSOLE_BAUD);
  delay(200);
  jura_begin();
  help();
}

void loop() {
  static String line;
  while (Serial.available()) {
    const char c = Serial.read();
    if (c == '\r' || c == '\n') {
      handle_line(line);
      line = "";
    } else if (line.length() < 100) {
      line += c;
    }
  }
  yield();
}
