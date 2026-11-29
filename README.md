# ESPHome Jura F90

An [ESPHome](https://esphome.io) external component that controls a **Jura Impressa F90**
coffee machine through its 7-pin service port (UART) and reads its counters.

Only the F90 is supported and tested. Other Jura models use other command codes.

## Features

- Commands such as power on/off, rinse, one/two cups, hot water, powder coffee,
  cup size, strength and steamer preheat
- Counters read with `RT:0000`: cups (single, double, S/M/L, powder), rinses,
  cleanings and descalings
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
  update_interval: 300s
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

- **update_interval** (*optional*, default `300s`): how often counters are polled.
- **last_response** (*optional*, text sensor): the last command and its reply.
- **cups_single**, **cups_double**, **cups_small**, **cups_medium**, **cups_large**,
  **cups_powder**, **rinses**, **cleanings**, **descalings** (*optional*, sensors):
  counters from `RT:0000`.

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
