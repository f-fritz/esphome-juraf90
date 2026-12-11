# ESPHome Jura F90

An [ESPHome](https://esphome.io) external component that controls a **Jura Impressa F90**
coffee machine through its 7-pin service port (UART): buttons and power, machine status,
counters, and custom text on the machine's display.

Only the F90 is supported and tested. Other Jura models use other command codes.

## Features

- Commands such as power on/off, rinse, one/two cups, hot water, powder coffee,
  cup size, strength and steamer preheat
- Machine status: power, heated up, rinse required now (e.g. after heating up), rinse
  due at power-off (after the machine has been used), water low, refill beans,
  drip tray missing
- The cup size and strength that "Start" will brew, which the example config shows as
  select entities
- Grounds container: the number of brews since it was emptied, and the same as a
  fill level in percent
- Counters read with `RT:00`: cups (single, double, S/M/L, powder), rinses,
  cleanings, descalings and brews since cleaning
- Custom text on the display: permanent or for a set time, scrolling when longer than
  16 characters, with umlauts and a bar graph
- A web page served by the ESP itself, for tablets and browsers (German)
- Home Assistant blueprints: show the grounds level after each brew, and a cleaning
  reminder
- Tools for working out unknown registers: dump, diff and watch them from Home
  Assistant, with the results in the ESPHome log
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
  - source: github://f-fritz/esphome-juraf90@v0.2.2  # or @main for the latest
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
- **default_cup_size** / **default_strength** (*optional*): `small` / `medium` / `large`
  and `mild` / `normal` / `strong`. Once per power-on, when the machine is heated up,
  not rinsing and shows no cup size or strength, the ESP presses that button. A
  selection already made is left alone.
- **quiet_while_busy** (*optional*, default `false`): experimental. While the machine is
  off, heating up or rinsing (`RR:30` not `0000`), read only `RR:1A` and `RR:30`, and
  resume full polling once it is idle. For testing whether polling disturbs the brew
  group at start-up; other sensors do not update during that time. The counters, which
  can't change while the machine is off, are still read once each time it is found
  off, e.g. right after the ESP boots and after the machine was switched off.
- **scroll_interval** (*optional*, default `500ms`): time between two steps of scrolling
  text. Can be changed at runtime with `id(jura).set_scroll_interval(ms)`. One display
  update takes roughly 0.45 s on the wire, so faster settings skip steps; the debug log
  reports after each pass how many.
- **web_page** (*optional*, default `false`): serve the web page described below. Needs
  `web_server:`.
- **last_response** (*optional*, text sensor): the last command sent with
  `send_command()` and its reply. Background polls do not update it.

Status (*optional*, binary sensors): **power**, **heated_up**, **requires_rinse_now**
(the machine asks for a rinse now, e.g. after heating up), **requires_rinse_later** (it
has been used and will rinse when switched off), **water_low**, **refill_beans**,
**tray_missing**, **lamps**.

Selection (*optional*, text sensors): **cup_size** (`Small` / `Medium` / `Large`) and
**strength** (`Mild` / `Normal` / `Strong`).

Grounds container (*optional*, sensors): **grounds_container_level** (number of brews
since it was emptied) and **grounds_container_percent** (the same as a fill level in
percent of **grounds_container_capacity**, *optional*, default `8`).

Counters (*optional*, sensors): **cups_single**, **cups_double**, **cups_small**,
**cups_medium**, **cups_large**, **cups_powder**, **rinses**, **cleanings**,
**descalings**, **brews_since_cleaning**.

### Display

`DA:` text replaces the machine's own "BITTE WÄHLEN" and its menu text:

- `id(jura).show_text("Hallo");` shows text until `id(jura).clear_text();`.
- `id(jura).show_text("Hallo", 10000);` shows it for 10 s, then brings back the
  permanent text, or the machine's own text if there is none.
- `id(jura).show_bar("TRESTER", 3, 8, 10000);` shows a label and a bar graph in the
  rest of the display: `TRESTER ███_____`.

Text is centred (pass `false` as a third argument to `show_text()` to left-align it),
and text longer than 16 characters scrolls in a loop at `scroll_interval`. The display
has no lower case, so text is shown in upper case. Umlauts work (`ß` becomes `SS`), and
so do `°`, `*`, `%`, `_` and quotes. Characters the display cannot show, such as `/`,
`!`, `#` and `&`, appear as `?`. The full character table is in
[docs/protocol.md](docs/protocol.md#character-set).

The example config adds a "Display text" box, a "Clear display" button and a "Show
grounds level" button, which shows the grounds level as a bar for 10 s. To show it
after every brew, use the blueprint below.

### Web page

The component can serve its own page for tablets and browsers at `http://jura-f90.local/`.
It needs neither internet nor Home Assistant. You can choose cup size and strength and
start a brew, use the other buttons, see the machine status and grounds level, send
text to the display, and see the statistics. It follows the browser's light or dark
mode.

![Web page on a tablet](docs/images/webpage.jpg)

```yaml
jura_f90:
  web_page: true

web_server:      # the page uses its live updates and commands
  port: 80
  ota: false     # otherwise /update accepts firmware without a password
```

[example/webpage.yaml](example/webpage.yaml) has this with comments, including optional
login. The page replaces ESPHome's standard page at `/` and adds about 40 KB to the
firmware, web server included. It finds entities by their names from the example
config, which are listed at the top of
[components/jura_f90/web/jura-f90.js](components/jura_f90/web/jura-f90.js). One or two
open pages at a time are fine; each costs the ESP8266 a few KB of RAM.

`/simple` shows the same page in a reduced form for everyday use: no hot water, steam
or display text, and instead of the full statistics only the coffee counters (total,
single, double, powder, small, medium, large), each for today and in total. "Today" is
counted by the browser itself (in its local storage), so the ESP needs no clock. It
counts from the values the browser saw last before today, so on a browser that is
rarely open, coffees made since its last visit count towards the day it is opened
again; "Heute auf 0 setzen" under the counters starts today from the current values. The
total is the sum of all six counters: the size buttons, the single and double shortcuts
and powder each count on their own. `/simple` is a simpler view, not access control: anyone on it can still open `/`.

### Home Assistant blueprints

Two automation blueprints in [blueprints/](blueprints/automation/jura_f90/). Import them
with the buttons, or copy the files to `config/blueprints/automation/jura_f90/`.

- **Show grounds level after a brew**: when a brew counter goes up ("Single cups",
  "Double cups", "Powder coffees"), it presses "Show grounds level".

  [![Import blueprint](https://my.home-assistant.io/badges/blueprint_import.svg)](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fgithub.com%2Ff-fritz%2Fesphome-juraf90%2Fblob%2Fmain%2Fblueprints%2Fautomation%2Fjura_f90%2Fshow_grounds_after_brew.yaml)
- **Cleaning reminder**: when "Cleanings" goes up, it stores today's date in a date
  helper, and it sends a notification when the last cleaning is more than 30 days ago
  (adjustable). Create the helper first: *Settings → Devices & services → Helpers →
  Create helper → Date and/or time → Date*, and set it to your last cleaning.

  [![Import blueprint](https://my.home-assistant.io/badges/blueprint_import.svg)](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fgithub.com%2Ff-fritz%2Fesphome-juraf90%2Fblob%2Fmain%2Fblueprints%2Fautomation%2Fjura_f90%2Fcleaning_reminder.yaml)

### Working out unknown registers

[example/discovery.yaml](example/discovery.yaml), included by the example config, adds
entities to pause polling, dump and diff all registers, watch one command and write
notes, all into the ESPHome log. The same is available from lambdas:
`set_polling_paused()`, `dump_registers()`, `diff_registers()`, `dump_counters()`,
`watch()` and `log_note()`. How to use them is described in
[docs/protocol.md](docs/protocol.md#capturing-data).

### Adding the optional files to your own config

[example/discovery.yaml](example/discovery.yaml) and
[example/webpage.yaml](example/webpage.yaml) are ESPHome packages. You don't have to
copy their blocks into your config by hand: ESPHome merges a package into the config,
and its `switch:`, `button:`, `text:` and other lists are added to the ones you already
have. Load them from GitHub, with the same `ref` as `external_components`:

```yaml
external_components:
  - source: github://f-fritz/esphome-juraf90@v0.2.2
    components: [jura_f90]

packages:
  discovery:
    url: https://github.com/f-fritz/esphome-juraf90
    files: [example/discovery.yaml]
    ref: v0.2.2
  webpage:
    url: https://github.com/f-fritz/esphome-juraf90
    files: [example/webpage.yaml]
    ref: v0.2.2
```

If the component and the packages come from different versions, ESPHome rejects options
the older one doesn't know (e.g. `[web_page] is an invalid option for [jura_f90]`).
The packages expect the component to have `id: jura`. Remove an entry to leave that
part out.

To follow the latest changes instead, use `@main` and `ref: main`, and add
`refresh: 0s` to all three: ESPHome keeps downloaded copies for a day by default, and
this makes it fetch them on every build.

### Command order

Commands from `send_command()` run first, then display updates, then register dumps,
then background polls. The status is read again right after each command.

The commands are listed in [docs/protocol.md](docs/protocol.md).

## Contributing

Enable the pre-commit hook once per clone. It blocks secrets, logs and raw captures:

```sh
git config core.hooksPath .githooks
```

Keep `secrets.yaml`, `*.log`, `*.csv`, `captures/` and notebooks with captured data
local. Add what you find out to [docs/protocol.md](docs/protocol.md).

## Credits

This project builds on what others found out about the Jura service port. It contains
none of their code: the component and the console sketch are independent
implementations of the protocol they described.

- [ryanalden/esphome-jura-component](https://github.com/ryanalden/esphome-jura-component):
  this project started as a fork of it. The counter positions in `RT:00` come from it.
- [Rookie0ne](https://github.com/Rookie0ne) found the F9 `FA:` button codes
  ([issue #4](https://github.com/ryanalden/esphome-jura-component/issues/4)), and they also work on the F90.
- [hn/jura-coffee-machine](https://github.com/hn/jura-coffee-machine) (Hajo Noerenberg) and
  [Q42/coffeehack](https://github.com/Q42/coffeehack) documented the service-port encoding.

## License

[MIT](LICENSE)
