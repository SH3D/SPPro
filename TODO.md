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

## Protocol questions

- [ ] Does the login expire? Poll one register for an hour or more and
      record what a query returns once it does. Hold this until the alarm
      is understood.
- [ ] Can the serial number be read, and from which address? The Zephyr
      plan needs it for the station identity.
- [ ] Why does a query at `0xa000` return `0xffff` on this unit, where
      selpi's documented example shows `0x0001`?

## SP LINK capture (longer term)

- [ ] Put a logging relay between SP LINK on Windows and the inverter and
      capture a full session. The `socat` command is in
      [docs/BRINGUP.md](docs/BRINGUP.md).
- [ ] Write a decoder that reads the capture and prints each frame as
      query or write, address, word count and CRC result, using the parser
      in `src/`.
- [ ] From the capture, read off the addresses SP LINK uses for the serial
      number, the model, the alerts and the event history.

## Zephyr module

- [ ] The plan is in [docs/ZEPHYR.md](docs/ZEPHYR.md). Its step 0.1 is
      done. Steps 0.2 to 0.4 are the items above.
