# Board changes

Two separate lists: [rework for the current board](#rework-for-the-current-board)
and [changes for the next revision](#next-revision). Don't mix them: the current
board stays on 5 V, the next one runs from 3V3.

Worked out on 2026-12-25 from a description of the board, without the schematic.

## The current board

- 5 V is routed to all the chips.
- Mux: TMUX1104DGSR ([datasheet](https://www.ti.com/lit/ds/symlink/tmux1104.pdf)).
- MUX_EN is on IO42 through R1 = 1k and R2 = 10k (assumed: 1k in series, 10k to ground).
- FORCE+ D is tied to 2V5 and FORCE- D to 1V5, so the common mode is 2 V.
- The sense signal is positive-only. It is amplified with 2V5 as the reference.

## Rework for the current board

Status: not done yet.

Only the ESP32-S3 GPIO connections change. The mux, amp, 2V5 and 1V5 stay as
they are. The GPIOs take 3.3 V at most, even though the board is powered from 5 V.

**Before any power-up**

- [ ] Check where 5 V enters the ESP32. The 5V/VIN pin of a dev board is fine. If
      it goes to a 3V3 pin or a bare module, do not power the board.
- [ ] Keep the amp output disconnected from the ESP32 until the divider is in.
- Avoid shorting the DUT terminals (see *Force current limit* below).

**Rework**

- [ ] Amp output to ADC pin: 10k in series, then 15k from the ADC pin to ground,
      with about 100 nF across the 15k. Replace an existing series resistor with
      the 10k, or cut the trace and bridge the cut with it. 5 V becomes 3.0 V.
- [ ] I²C or other pull-ups to 5 V, if any: move them to 3V3.
- [ ] Any other 5 V chip output into a GPIO: the same 10k/15k divider, without the
      capacitor for fast digital signals.

MUX_EN and the select lines (A0, A1) need no change: the mux reads 1.49 V and up
as a high at VDD = 5 V. EN is active-high, so the 10k to ground keeps the mux off
during boot.

**Before connecting the ESP32**

- [ ] With it unplugged, power the board and measure every GPIO pad, including with
      the amp output at its highest. Nothing should read above 3.3 V.

**Firmware on this board:** zero signal reads about 1.5 V at the ADC pin and full
scale about 3.0 V. Amp output = reading × 1.667.

**Parts:** 10k, 15k, 100 nF, thin wire.

## Next revision

### Decided

1. Power the muxes and the ESP32-S3 from 3V3, not 5 V: configure the buck converter
   for 3V3 from 9 V. (2026-12-25)
2. Power the amp from 3V3 too, not 5 V. (2026-12-25)
3. Change the amp reference from 2V5 to 0.25 V. (2026-12-25)

### Open: suggested, not decided

- **Making the 0.25 V:** a 90k/10k divider from 2V5 (90.9k is the nearest 1% value),
  followed by an op-amp buffer, since REF needs a low-impedance drive.
- **Gain:** about 2.4 V divided by the largest sense voltage, for a 0.25 to 2.65 V
  output.
- **Force current limit:** a 10 Ω resistor in series with FORCE+. The mux handles
  150 mA continuous (120 mA at a chip temperature of 85 °C). With 1 V across two
  switches, a shorted DUT draws about 135 mA at 3V3 (3.7 Ω each, typical) and
  250 mA at 5 V (2 Ω each).
- **Amp part number:** still needed, to check that it runs from 3V3 and handles the
  2 V common mode at the chosen gain.
