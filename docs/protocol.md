# Jura F90 service-port protocol

Notes for the Jura Impressa F90 (7-pin service port). Other models use different
command codes, and nothing here has been tested on them.

## Physical layer

- UART at 9600 baud, 8N1, 5 V logic. Use a level shifter with a 3.3 V ESP.
- Each payload byte is sent as **four** UART bytes. Each of those bytes is `0xFF`
  with two payload bits placed at bit 2 and bit 5, least significant pair first:

  | UART byte | bit 2 carries | bit 5 carries |
  |-----------|---------------|---------------|
  | 1         | payload bit 0 | payload bit 1 |
  | 2         | payload bit 2 | payload bit 3 |
  | 3         | payload bit 4 | payload bit 5 |
  | 4         | payload bit 6 | payload bit 7 |

  Example: `A` (0x41) is sent as `DF DB DB DF`.
- Leave about 8 ms between payload characters.
- Commands are ASCII and end with `\r\n`. Replies use the same encoding and also
  end with `\r\n`. Reads echo the command prefix in lower case (`RT:00` → `rt:…`);
  buttons, power and display commands answer `ok:`.

## Commands

### Power and tests (`AN:`)

| Command | Effect                 |
|---------|------------------------|
| `AN:01` | Switch on              |
| `AN:02` | Switch off             |
| `AN:03` | Display test           |
| `AN:04` | Touch test (unconfirmed) |
| `AN:05` | Button test (unconfirmed) |

### Buttons (`FA:`)

| Command | Effect                          |
|---------|---------------------------------|
| `FA:02` | Rinse                           |
| `FA:06` | One cup                         |
| `FA:07` | Two cups                        |
| `FA:09` | Preheat milk frother / steamer  |
| `FA:0A` | Hot water                       |
| `FA:0B` | Powder coffee                   |
| `FA:0D` | Cup size large                  |
| `FA:0E` | Cup size medium                 |
| `FA:0F` | Cup size small (espresso)       |
| `FA:10` | Strength mild                   |
| `FA:11` | Strength normal                 |
| `FA:12` | Strength strong                 |
| `FA:15` | Cleaning program (untested here) |
| `FA:18` | Enter menu                      |
| `FA:19` | Start                           |

### Counters (`RT:00`)

`RT:00` returns `rt:` followed by 64 hex characters (32 bytes). Positions below
count characters of the whole reply, so the first payload character is at 3.

| Hex chars | Meaning                                   | Confidence |
|-----------|-------------------------------------------|------------|
| 3–6       | Single cups                               | known      |
| 7–10      | Double cups                               | known      |
| 11–14     | Small cups                                | confirmed on hardware |
| 15–18     | Medium cups                               | known      |
| 19–22     | Large cups                                | known      |
| 23–26     | Descalings                                | unsure     |
| 27–30     | Powder coffees                            | known      |
| 31–34     | Rinses                                    | known      |
| 35–38     | Cleanings                                 | known      |
| 61–62     | Brews since the grounds container was emptied | one confirmed reset |
| 65–66     | Brews since cleaning (same value as `RR:4A`) | likely  |

The lifetime counters never read 0 on a working machine, so the component treats a
0 as a bad read and does not publish it. The grounds container holds about 8 brews
before the machine asks to empty it.

`RT:10` … `RT:A0` read further 32-byte blocks. Changing settings (aroma,
temperature, language, cup volume) changes bytes in the `RT:20` and `RT:80`
blocks. The exact fields are not mapped yet.

### Display (`DA:`, `DR:`)

| Command      | Effect                                              |
|--------------|-----------------------------------------------------|
| `DA:<text>`  | Replace the idle text ("BITTE WÄHLEN") and menu text |
| `DR:`        | Give the display back to the machine                |

`DA:` only overwrites as many positions as it is sent, and the rest of the display
shows garbage, so always send exactly 16 characters, padded with spaces. The text
stays until `DR:`. It replaces the machine's own text in the menu as well. These
menu entries still draw their own text over it: Wasserhärte, 1 Tasse, Dampfportion
and Automatische Ausschaltzeit. On Bezüge the counter is still shown on the right.

One `DA:` with 16 characters is 21 characters on the wire, about 170 ms at 8 ms per
character, plus the reply. Scrolling text therefore needs roughly 0.45 s per step,
including the component's 250 ms pause between commands.

#### Character set

The display only draws codes `0x20`–`0x5F`. Codes `0x00`–`0x1F` and everything from
`0x60` (lower case and up) show garbage, so text must be upper case. Digits, `A`–`Z`
and `: ; < = > ? @` are ASCII; the rest differs:

| Code   | ASCII | F90 display                                   |
|--------|-------|-----------------------------------------------|
| `0x20` | space | space                                         |
| `0x21` | `!`   | `_`                                           |
| `0x22` | `"`   | filled box                                    |
| `0x23` | `#`   | `Ä`                                           |
| `0x24` | `$`   | `Ö`                                           |
| `0x25` | `%`   | `Ü`                                           |
| `0x26` | `&`   | large `*`                                     |
| `0x27` | `'`   | small 2×2 square at the top                   |
| `0x28` | `(`   | raised `(`, like an opening quote             |
| `0x29` | `)`   | raised `)`, like a closing quote              |
| `0x2A` | `*`   | `°`                                           |
| `0x2B` | `+`   | `+`                                           |
| `0x2C` | `,`   | `,`                                           |
| `0x2D` | `-`   | `-`                                           |
| `0x2E` | `.`   | `.`                                           |
| `0x2F` | `/`   | `%`                                           |
| `0x5B` | `[`   | bar: leftmost column + bottom row             |
| `0x5C` | `\`   | bar: two leftmost columns + bottom row        |
| `0x5D` | `]`   | bar: 2nd and 3rd column + bottom row          |
| `0x5E` | `^`   | bar: 3rd and 4th column + bottom row          |
| `0x5F` | `_`   | bar: 4th and last column + bottom row         |

There is no `/`, `!`, `#`, `$`, `&`, `(`, `)`, `[`, `]` or `ß`. `show_text()` sends `ß`
as `SS`, `(` `)` and quotes as the raised strokes, and everything it cannot show as `?`.
The `0x5B`–`0x5F` pieces look like a narrow block sliding along a baseline, perhaps an
activity animation. `show_bar()` draws bar graphs with the filled box (`0x22`) for full
cells and `_` (`0x21`) for empty ones instead.

### Input status (`IC:`)

`IC:` returns `ic:` plus four hex bytes. Observations for the first byte:

| Bit    | Observation                                      |
|--------|--------------------------------------------------|
| `0x40` | Toggles constantly, meaning unknown              |
| `0x10` | Set when the drip tray is inserted               |
| `0x08` | Cleared while the machine asks to fill water     |
| `0x01` | Set once the water tank is filled / machine on   |

These are not confirmed well enough to be exposed as sensors yet.

### RAM / registers (`RR:xx`)

`RR:00` … `RR:FE` (step 2) return one 16-bit word each (`rr:XXXX`). The mappings
below come from comparing labeled register dumps across many machine states,
then checking on a real F90. "Bit n" counts from the least significant bit.

| Register | Test             | Meaning                                         |
|----------|------------------|-------------------------------------------------|
| `RR:1A`  | bit 4            | Machine is on (`0010` when idle; other bits change briefly) |
| `RR:0E`  | `== 0400`        | Drip tray missing (`0000` when inserted)        |
| `RR:DA`  | `== 0024`        | Water tank needs refilling (`8024` when fine)   |
| `RR:04`  | bit 2            | Refill beans                                    |
| `RR:04`  | bit 7            | Used since the last rinse: rinses at power-off  |
| `RR:04`  | bit 10           | Heated up and ready to brew                     |
| `RR:30`  | `== 9000`        | "Rinse" prompt on the display, e.g. after heating up |
| `RR:30`  | bit 13           | Rinsing                                         |
| `RR:66`  | bit 0            | Lamps (small sample, less certain)              |
| `RR:74`  | bits 1 / 2 / 3   | Selected cup size: large / medium / small       |
| `RR:74`  | bits 5 / 6 / 7   | Selected strength: mild / normal / strong       |

`RR:04` packs several independent flags, so read single bits there and do not compare
the whole word. `RR:30` has only been seen as `0000` (idle), `8000` (cold / heating),
`9000` (rinse requested), `B000` (rinsing after the request) and `3000` (other rinses,
including at power-off). `RR:74` is the selection the machine will brew when START is
pressed.

#### Brew group not initialised (open)

Sometimes, after power-on and the rinse, the first brew only re-initialises the brew
group: the counters go up, but no coffee comes out, and it can take one or two more
tries. It may happen only while the ESP is connected and polling, but that is not
confirmed. One capture went from that state, through a rinse that fixed it, to a
normal coffee. These two bits went from set to cleared with the rinse and stayed
cleared through the coffee:

| Register | Bit | Bad boot | After rinse / coffee |
|----------|-----|----------|----------------------|
| `RR:1C`  | 3   | `0009`   | `0001`               |
| `RR:5A`  | 8   | `0300`   | `0200`               |

The rinse also changed many measurement-like registers, so this is a guess. A later
dump of a correctly initialised machine (after several rinses) read `RR:1C = 0009`
and `RR:5A = 0100`, so both bits were set there too, which speaks against both. The
`brew_group_guess_1c` and `brew_group_guess_5a` binary sensors expose both bits, so
they can be compared with what the machine actually does.

Not found yet: a clean "ready" bit (it looks like a combination of other states) and
the current brewing step.

## Capturing data

Most mappings in this file were found the same way: read all registers, change one
thing on the machine, read them again and compare. There are two ways to do that.

**With the ESPHome device in the machine:** the example config includes
[`example/discovery.yaml`](../example/discovery.yaml), which adds these entities
(under the device's configuration section in Home Assistant):

| Entity           | What it does                                                    |
|------------------|-----------------------------------------------------------------|
| Pause polling    | Stops the background status and counter reads                   |
| Dump registers   | Reads `RR:00`–`RR:FE` (about 15 s)                              |
| Diff registers   | Reads them again and logs only what changed, with the bits      |
| Dump counters    | Reads `RT:00`–`RT:A0`                                           |
| Watch command    | Repeats a command every 0.5 s and logs each change; empty stops |
| Log note         | Writes `# your note` into the log                               |
| Raw command      | Sends one command; the answer shows in `Last response`          |

Everything is written to the ESPHome log. Save a session with
`esphome logs jura-f90.yaml | tee captures/tray.log`, or copy it from the ESPHome
dashboard. A diff looks like this:

```text
[I][jura_f90]: # tray in place
[I][jura_f90]: ## diff RR:00-RR:FE
[I][jura_f90]: RR:0E  0000 -> 0400  bits 10+
[I][jura_f90]: ## 1 registers changed
```

`10+` means bit 10 was set, `10-` that it was cleared.

**With a spare ESP on a serial terminal:** the [Jura console](../tools/jura-console/README.md)
sketch offers the same commands typed into a terminal on your computer, without
ESPHome or Wi-Fi.

Keep raw captures on your machine. The repo's `.gitignore`
and pre-commit hook stop `*.log`, `*.csv` and notebooks from being committed.
