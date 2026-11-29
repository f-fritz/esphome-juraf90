# Jura console

A small Arduino sketch for exploring the machine's service port by hand. You type
commands into a serial terminal on your computer, and the ESP sends them to the
machine and prints the answers. It is meant for finding out what registers mean,
for example which bit changes when the drip tray is removed.

It does not replace the ESPHome component. Flash it to a spare ESP, or temporarily
to the one in the machine.

The ESPHome component can do the same from the device already in the machine:
see the discovery entities in [docs/protocol.md](../../docs/protocol.md#capturing-data).
This sketch is handy when ESPHome isn't set up yet, or to rule ESPHome out.

## What you need

- An ESP8266 board (NodeMCU, Wemos D1 mini) or an ESP32 board, with a USB cable
- The same wiring as for the ESPHome component: level shifter, ESP TX to the
  machine's RX, ESP RX to the machine's TX, GND
  - ESP8266: D1 = TX, D2 = RX
  - ESP32: GPIO17 = TX, GPIO16 = RX

  The pins are set at the top of `jura-console.ino`.
- One of: the Arduino IDE, `arduino-cli`, or PlatformIO

No extra libraries are needed.

## Flashing

**Arduino IDE:** install the board package (*Tools → Board → Boards Manager*,
"esp8266" or "esp32"), open `jura-console.ino`, pick your board and port, and click
*Upload*.

**arduino-cli:**

```sh
arduino-cli core install esp8266:esp8266 \
  --additional-urls https://arduino.esp8266.com/stable/package_esp8266com_index.json
arduino-cli compile --upload -b esp8266:esp8266:nodemcuv2 -p /dev/ttyUSB0 tools/jura-console
```

**PlatformIO:**

```sh
pio ci --board nodemcuv2 tools/jura-console/jura-console.ino   # build only
```

Replace `/dev/ttyUSB0` with your port. On macOS it looks like `/dev/cu.usbserial-1410`;
on Windows it is a `COM` port.

## Using it

Open a serial terminal at **115200 baud**. It shows the list of commands:

| Command        | What it does                                                    |
|----------------|-----------------------------------------------------------------|
| `RR:04`, `TY:` | Send any command and print the answer                           |
| `dump rr`      | Read all registers `RR:00` to `RR:FE`                           |
| `dump rt`      | Read all pages `RT:00` to `RT:A0`                               |
| `diff`         | Read `RR:00` to `RR:FE` again and print only what changed       |
| `watch RR:30`  | Repeat a command every 0.5 s and print each change; Enter stops |
| `raw 3000`     | Print the raw, undecoded bytes the machine sends for 3 s        |
| `# note`       | Write a note into the output, with the time                     |

Commands are not case-sensitive. Buttons (`FA:..`) and power (`AN:..`) work too, so be
careful: the machine will really brew.

### Example: which register changes when the drip tray is removed?

```text
dump rr
# tray in place
diff                        <- after removing the tray
## diff RR:00-RR:FE at 00:03:12
RR:0E  0000 -> 0400  bits 10+
## 1 registers changed
# tray removed
```

`diff` compares against the previous `dump rr` or `diff`. `10+` means bit 10 was set,
`10-` that it was cleared. Some registers change all the time (counters, timers), so
repeat the change a few times. The register that follows it every time is the one.

`watch` is useful for states that change on their own, such as heating up or
rinsing:

```text
watch RR:30
00:10:02  RR:30 -> rr:8000
00:10:41  RR:30 -> rr:9000
00:11:05  RR:30 -> rr:B000
```

### Saving a session to a file

Write a `# note` before and after each thing you do on the machine. The log then
explains itself, and there is nothing to add afterwards. To save everything to a
file:

```sh
mkdir -p captures
arduino-cli monitor -p /dev/ttyUSB0 -c baudrate=115200 | tee captures/tray.log
# or
pio device monitor -b 115200 | tee captures/tray.log
```

In the Arduino IDE's Serial Monitor you can select all and copy instead.

`captures/` and `*.log` are git-ignored, and the pre-commit hook refuses them. Keep
raw sessions local and add only what you found to [docs/protocol.md](../../docs/protocol.md).

## Troubleshooting

- **Every command says `(no reply)`:** swap TX and RX. Check GND and the level shifter.
- **Replies are garbled:** another device (for example the ESP running the ESPHome
  component) may be sending at the same time. Disconnect it.
- **`raw` prints `FF` floods or nothing at all:** the wiring or level shifter is the
  likely cause, not the sketch.
