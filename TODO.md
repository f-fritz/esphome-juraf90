# To do

Open questions about the F90 and things to try. Register background is in
[docs/protocol.md](docs/protocol.md).

## Find a heater temperature register

The machine must measure its heater temperature to decide when it is heated up; "Heated
up" (`RR:04` bit 10) is only the yes/no result. The raw value is probably in an unmapped
register. Candidates from the dumps of 2026-12-11 (unproven, they only look like
measurements):

| Register | Values seen | Notes |
|----------|-------------|-------|
| `RR:62`  | `0148` after start-up, then `00ED` / `00EE` / `00ED` when warm | best guess; this type of sensor usually reads lower when hotter |
| `RR:08`  | `001E`, `008C`, `0000`, `008F`, `008B`, `0086` | could also be a pump timer or flow count |
| `RR:3E`  | `0011`, `002A`, `0003`, `0027`, `0024` | could also be a flow measurement |

Test:

1. Leave the machine off for an hour or more, so it is really cold.
2. Turn on "Pause polling" and set "Watch command" to `RR:62`.
3. Switch the machine on and let it heat up until the rinse prompt.

A temperature should change steadily while heating, level off when "Heated up" turns on,
and jump during the rinse. If `RR:62` stays flat, repeat with `RR:08` and `RR:3E`.

If one fits: add it as a raw "Heater temperature" sensor, and work out a °C conversion
later from a few reference points.

## Brew group not initialised after power-on

Sometimes the first brew after power-on and rinse only re-initialises the brew group
(counters go up, no coffee). No register for it is known; `RR:1C` bit 3 and `RR:5A` bit 8
were ruled out (see docs/protocol.md).

- Running test: `quiet_while_busy: true` (since v0.2.0). Note every start-up where the
  first coffee fails. If it no longer happens, polling during start-up was the cause and
  the option could become the default.
- If it happens again: run "Dump registers" before the failing brew and "Diff registers"
  right after it, without a rinse in between.

## Smaller open points

- Confirm over more cycles that the grounds container counter (`RT:00` chars 61–62)
  resets when the container is emptied.
- Confirm `RR:30 == 9000` as the "rinse" prompt over more start-ups.
- Find a clean "ready" bit and the current brewing step.
- Confirm that the cup size and strength buttons (`FA:0D`…`FA:12`) only select and never
  start a brew; `default_cup_size` / `default_strength` rely on it.
