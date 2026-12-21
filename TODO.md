# TODO

Open items after the first successful bench run on 2026-12-17
([docs/BRINGUP.md](docs/BRINGUP.md)).

## At the inverter

- [ ] The unit was beeping during the bench session and the alarm was
      silenced. The lit indicator was reported from memory as "maintenance
      or something like that", which is probably the Service Required LED.
      The expansion board was not connected at the time and no battery
      temperature sensor is fitted, and either may be the cause. Reconnect
      the board, see whether the alarm clears, and read the alert text and
      event history in SP LINK.
- [ ] Compare the decoded power and energy values with SP LINK.
- [ ] Find out whether the unit is Series 1 or Series 2, and whether it is
      an SPMC240 or SPMC241. SP LINK shows both.
- [ ] Settle the sign of `Shunt1Power`. It read -38 W on the solar shunt at
      about 6 pm.

## Code

- [x] Decode `BatteryTemperature` raw `0x7fff` as NAN, with a unit test.
      Confirmed 2026-12-17 that no sensor is fitted on the bench unit.
- [ ] `BatteryTemperature` is typed `u16`, so a temperature below zero
      would decode as a large positive value. Check the type against a unit
      with a sensor fitted.
- [ ] Add alarm and fault registers to the table once their addresses are
      known, so the cause of an alarm can be read over serial.
- [ ] Add the not-yet-mapped registers listed in the README.
- [ ] Add the confirmed candidates to `SPPRO_REGISTERS` and tag a release,
      so OGLAST2 can publish them: AC volts, frequency, charge stage and
      the internal temperatures (docs/ZEPHYR.md step 6).

## Protocol questions

- [ ] Does an idle login expire? With continuous polling it does not:
      32 minutes at one poll every 10 seconds on 2026-12-17 kept status 1
      throughout, and the 12 hour snapshot series that followed read
      normally to the end. A session left idle has not been tested. The
      Zephyr session checks the status word on every poll, so either
      answer is handled.
- [ ] Can the serial number be read, and from which address? The Zephyr
      plan needs it for the station identity.
- [x] Why does a query at `0xa000` return `0xffff` on this unit, where
      selpi's documented example shows `0x0001`? It reads `0xffff` before
      login and `0x0001` after it.
- [ ] A multi-word query starting at `0xa000` fails while a one-word query
      there works. Capture the failing reply with a hex trace.
- [ ] Confirm the candidate registers in docs/PROTOCOL.md (AC volts,
      frequency, battery current, internal temperatures, charge stage).
      The overnight series covers charging only. Take another `sppro-dump`
      of `0xa000` to `0xa3ff` with the inverter discharging and under a
      larger load, and compare.

## SP LINK capture (longer term)

- [ ] Put a logging relay between SP LINK on Windows and the inverter and
      capture a full session. The `socat` command is in
      [docs/BRINGUP.md](docs/BRINGUP.md).
- [ ] Write a decoder that reads the capture and prints each frame as
      query or write, address, word count and CRC result, using the parser
      in `src/`.
- [ ] From the capture, read off the addresses SP LINK uses for the serial
      number, the model, the alerts and the event history.

## Node hardware

- [x] First hardware run of `samples/monitor`, 2026-12-19: a LilyGO T3-S3
      and a SparkFun MAX3232 breakout. Loopback passed at the TTL pins and
      through the level shifter, the OLED started, and on the inverter it
      logged in and showed live values.
- [ ] The ESP32-S3 boot ROM prints on GPIO43 at reset. Decide whether the
      inverter link stays on those pins or moves to another UART.
- [ ] Ten HW-027 MAX3232 breakouts ordered 2026-12-17. When they arrive,
      bench test one before it goes near the inverter: power from 3.3 V,
      find the RS-232 output pad (about -6 V idle) and the TTL output pad
      (3.3 V idle) with a multimeter, check the chip stays cool, then
      loop the RS-232 data pads and run `sppro probe`. Record the pad
      layout in docs/ZEPHYR.md step 4.
- [ ] Choose the node board and how it is powered (docs/ZEPHYR.md step 4).

## Zephyr module

- [x] Module glue, UART session, shell, sample and `native_sim` tests
      (docs/ZEPHYR.md steps 1 to 3), built 2026-12-19.
- [x] Tagged v0.2.0 and pinned in OGLAST2's `west.yml`, 2026-12-20.
- [x] OGLAST2 behaviour and password storage (OGLAST2 `docs/SPPRO.md`).
      Running on a T3-S3 against the bench inverter on 2026-12-20: it
      reads the inverter and a hub on the production network received its
      frames.
- [ ] Codec rows for signed battery power, the shunts and the energy
      counters (docs/ZEPHYR.md step 6), and the behaviour's `native_sim`
      test (step 7).
