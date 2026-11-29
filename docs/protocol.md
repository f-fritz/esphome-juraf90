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
  end with `\r\n`. Replies echo the command prefix in lower case (`RT:` → `rt:`).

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

### Counters (`RT:0000`)

`RT:0000` returns `rt:` followed by 16-bit words in hex. The first nine words are:

| Word | Hex chars | Meaning              |
|------|-----------|----------------------|
| 0    | 3–6       | Single cups          |
| 1    | 7–10      | Double cups          |
| 2    | 11–14     | Small cups           |
| 3    | 15–18     | Medium cups          |
| 4    | 19–22     | Large cups           |
| 5    | 23–26     | Descalings (unsure)  |
| 6    | 27–30     | Powder coffees       |
| 7    | 31–34     | Rinses               |
| 8    | 35–38     | Cleanings            |

`RT:00` … `RT:A0` read further 32-byte blocks. Changing settings (aroma,
temperature, language, cup volume) changes bytes in the `RT:20` and `RT:80`
blocks. The exact fields are not mapped yet.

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

`RR:00` … `RR:FE` (step 2) return one 16-bit word each (`rr:XXXX`). These
words change with cup size, strength, ready state, rinse request, bean / water
refill and the current brewing step. Mapping them to sensors is in progress.

## Capturing data

Use the `Raw command` text entity of the example config and watch `Last response`
or the ESPHome logs. Keep raw captures on your machine. The repo's `.gitignore`
and pre-commit hook stop `*.log`, `*.csv` and notebooks from being committed.
