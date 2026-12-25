# Board changes

Two separate lists: [rework for the current board](#rework-for-the-current-board)
and [changes for the next revision](#next-revision). Don't mix them: the current
board stays on 5 V, the next one runs from 3V3.

Worked out on 2026-12-25 from a description of the board and the firmware, without
the schematic.

## The current board

- 5 V is routed to all the chips.
- Mux: TMUX1104DGSR ([datasheet](https://www.ti.com/lit/ds/symlink/tmux1104.pdf)).
- MUX_EN is on IO42 through R1 = 1k and R2 = 10k. **Unclear:** the firmware uses IO42
  as an input (the zero button) and never drives MUX_EN.
- VSNS (amp output) goes to IO3 and AREF (2V5) to IO5.
- FORCE+ D is tied to 2V5 and FORCE- D to 1V5, so the common mode is 2 V.
- The sense signal is amplified with 2V5 as the reference.

## Rework for the current board

Status: not done yet.

Only the ESP32-S3 GPIO connections change. The mux, amp, 2V5 and 1V5 stay as
they are. The GPIOs take 3.3 V at most, even though the board is powered from 5 V.

**Before any power-up**

- [ ] Check where 5 V enters the ESP32. The 5V/VIN pin of a dev board is fine. If
      it goes to a 3V3 pin or a bare module, do not power the board.
- [ ] Keep the amp output disconnected from the ESP32 until the divider is in.
- [ ] Find out what drives MUX_EN. If it comes from 5 V through 1k with 10k to ground,
      IO42 sees about 4.5 V, which is too high: disconnect it from IO42.
- Avoid shorting the DUT terminals (see *Force current limit* below).

**Rework**

- [ ] VSNS to IO3: 10k in series, then 15k from IO3 to ground, with at most 10 nF
      across the 15k. Replace an existing series resistor with the 10k, or cut the
      trace and bridge the cut with it. 5 V becomes 3.0 V. (100 nF is too much: the
      muxes switch every 1 ms, and it would not settle in time.)
- [ ] AREF to IO5: the same divider with matched resistors (0.1%), so both signals
      are scaled alike. 2.5 V becomes 1.5 V.
- [ ] I²C or other pull-ups to 5 V, if any: move them to 3V3.
- [ ] Any other 5 V chip output into a GPIO: the same 10k/15k divider, without the
      capacitor for fast digital signals.

The select lines (A0 on IO1, A1 on IO2) need no change: the mux reads 1.49 V and up
as a high at VDD = 5 V. EN is active-high, so it must be high for the muxes to work.

**Before connecting the ESP32**

- [ ] With it unplugged, power the board and measure every GPIO pad, including with
      the amp output at its highest. Nothing should read above 3.3 V.

**Firmware for the dividers:** not done yet. AREF now reads 1500 mV at IO5, but the
firmware expects 2500 ± 250 and would treat it as a fault. `AREF_MV` in `spin.h`
and the tolerance and output scale that go with it have to change (amp output =
reading × 1.667).

**Parts:** two 10k and two 15k (0.1%), up to two 10 nF, thin wire.

## Next revision

### Decided

1. Power the muxes and the ESP32-S3 from 3V3, not 5 V: configure the buck converter
   for 3V3 from 9 V. (2026-12-25)
2. Power the amp from 3V3 too, not 5 V. (2026-12-25)
3. Change the amp reference from 2V5 to about 1.65 V, the middle of the 3V3 supply.
   (2026-12-25) The sensor's offset changes sign as the current spins, and the field
   can point either way, so the output needs room on both sides of zero.

### Open: suggested, not decided

- **Making the reference:** a divider from 2V5 followed by an op-amp buffer, since REF
  needs a low-impedance drive. 5.1k on top and 10k to ground gives 1.656 V.
- **Gain:** about 1.4 V divided by the largest sense voltage of either sign, offset
  included. The output then stays between about 0.25 and 3.05 V.
- **Firmware:** `AREF_MV` in `spin.h` has to match the new reference.
- **Force current limit:** a 10 Ω resistor in series with FORCE+. The mux handles
  150 mA continuous (120 mA at a chip temperature of 85 °C). With 1 V across two
  switches, a shorted DUT draws about 135 mA at 3V3 (3.7 Ω each, typical) and
  250 mA at 5 V (2 Ω each).
- **Amp part number:** still needed, to check that it runs from 3V3 and handles the
  2 V common mode at the chosen gain.
