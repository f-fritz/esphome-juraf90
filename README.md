# ESPHome Jura F90

An [ESPHome](https://esphome.io) external component that controls a **Jura Impressa F90**
coffee machine through its 7-pin service port (UART) and reads its counters.

Only the F90 is supported and tested. Other Jura models use other command codes.

## Features

- Commands such as power on/off, rinse, one/two cups, hot water, powder coffee,
  cup size, strength and steamer preheat
- Machine status: power, heated up, rinse required (now / soon), rinsing, water low,
  refill beans, drip tray missing
- The cup size and strength that "Start" will brew, which the example config shows as
  select entities
- Grounds container fill level (brews since it was emptied, and a percentage)
- Counters read with `RT:00`: cups (single, double, S/M/L, powder), rinses,
  cleanings, descalings and brews since cleaning
- Custom text on the display, permanent or for a set time, and the grounds
  container level after each brew
- A raw command entity and a "last response" sensor for protocol exploration
- Non-blocking UART handling, so the ESP does not stall while waiting for the machine

## Hardware

- ESP8266 board (for example a NodeMCU or Wemos D1 mini)
- 3.3 V ↔ 5 V logic level converter
- Connection to the machine's 7-pin service port (TX, RX, GND, 5 V)

The original project has wiring photos and a connection diagram:
[ryanalden/esphome-jura-component](https://github.com/ryanalden/esphome-jura-component).
If nothing comes back, swap TX and RX.

## Usage

```yaml
external_components:
  - source: github://f-fritz/esphome-juraf90@main
    components: [jura_f90]

uart:
  id: uart_bus
  tx_pin: D1
  rx_pin: D2
  baud_rate: 9600

jura_f90:
  id: jura
  power:
    name: "Power state"
  water_low:
    name: "Water low"
  cups_single:
    name: "Single cups"

button:
  - platform: template
    name: "One cup"
    on_press:
      - lambda: id(jura).send_command("FA:06");
```

A complete config is in [example/jura-f90.yaml](example/jura-f90.yaml). Copy
[example/secrets.example.yaml](example/secrets.example.yaml) to `example/secrets.yaml`
and fill in your own values. That file is git-ignored.

### Configuration variables

- **update_interval** (*optional*, default `10s`): how often the status registers are polled.
- **counters_update_interval** (*optional*, default `60s`): how often `RT:00` is read.
- **scroll_interval** (*optional*, default `500ms`): time between two steps of scrolling
  text. Can be changed at runtime with `id(jura).set_scroll_interval(ms)`. One display
  update takes roughly 0.45 s on the wire, so faster settings skip steps; the debug log
  reports after each pass how many.
- **last_response** (*optional*, text sensor): the last command sent with
  `send_command()` and its reply. Background polls do not update it.

Status (*optional*, binary sensors): **power**, **heated_up**, **requires_rinse_now**,
**requires_rinse_later**, **rinsing**, **water_low**, **refill_beans**, **tray_missing**,
**lamps**.

Selection (*optional*, text sensors): **cup_size** (`Small` / `Medium` / `Large`) and
**strength** (`Mild` / `Normal` / `Strong`).

Grounds container (*optional*, sensors): **grounds_container_level** (brews since emptied)
and **grounds_container_percent**, computed from **grounds_container_capacity**
(*optional*, default `8`).

Counters (*optional*, sensors): **cups_single**, **cups_double**, **cups_small**,
**cups_medium**, **cups_large**, **cups_powder**, **rinses**, **cleanings**,
**descalings**, **brews_since_cleaning**.

To show text on the display instead of "BITTE WÄHLEN", call
`id(jura).show_text("Hello");`. It stays until `id(jura).clear_text();`. With a duration,
`id(jura).show_text("Hello", 10000);` shows the text for 10 s and then brings back the
permanent text, or the machine's own text if there is none. Text is centred and padded
to the display's 16 characters (pass `false` as a third argument to left-align it),
text longer than 16 characters scrolls through the display in a loop, and lower case is shown as upper case because the display has no lower-case
letters. Umlauts work (Ä, Ö, Ü; ß becomes `SS`), and so do `°`, `*`, `%`, `_` and quotes.
Characters the display cannot show, such as `/`, `!`, `#` and `&`, appear as `?`; the
full character table is in [docs/protocol.md](docs/protocol.md#character-set). The example
`id(jura).show_bar("TRESTER", 3, 8, 10000);` shows a label with a bar graph in the rest
of the display ("TRESTER ███_____"). The example
config shows the grounds container level as such a bar for 10 s after each brew, and
has a "Show grounds level" button that does the same on demand.

Commands from `send_command()` run before background polls, and the status is read
again right after each one.

The commands are listed in [docs/protocol.md](docs/protocol.md).

## Contributing

Enable the pre-commit hook once per clone. It blocks secrets, logs and raw captures:

```sh
git config core.hooksPath .githooks
```

Keep `secrets.yaml`, `*.log`, `*.csv` and notebooks with captured data local.

## Credits

- [ryanalden/esphome-jura-component](https://github.com/ryanalden/esphome-jura-component):
  this project started as a fork of it.
- [Rookie0ne](https://github.com/Rookie0ne) found the F9 `FA:` button codes
  ([issue #4](https://github.com/ryanalden/esphome-jura-component/issues/4)), and they also work on the F90.
- The service-port encoding is documented by
  [hn/jura-coffee-machine](https://github.com/hn/jura-coffee-machine) (Hajo Noerenberg) and
  [Q42/coffeehack](https://github.com/Q42/coffeehack).

## License

[MIT](LICENSE)
