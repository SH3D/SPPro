# SP PRO monitor (Zephyr sample)

Logs in to a Selectronic SP PRO over a UART and polls battery volts, state
of charge, battery power, AC source power and AC load power every 5 seconds.
The values go to the log, and to a display when the board has one. The
`sppro` shell command runs on the console alongside it.

The sample writes nothing to the inverter apart from the login response.

## Boards

| Board | UART | Display |
|---|---|---|
| LilyGO T3-S3 (`lilygo_t3s3/esp32s3/procpu`) | `uart0`, GPIO43 TX, GPIO44 RX | the on-board OLED |
| ESP32-S3-DevKitC (`esp32s3_devkitc/esp32s3/procpu`) | `uart1`, GPIO17 TX, GPIO18 RX | none |

The T3-S3 board definition lives in OGLAST2 (`boards/lilygo/lilygo_t3s3`),
which is a module of the `~/oglas` west workspace, so builds from that
workspace find it without `BOARD_ROOT`.

For another board, add `boards/<board>.overlay` with a `sppro-uart` alias
pointing at an enabled UART set to 57600 baud. A board with a
`zephyr,display` chosen node gets the screen by adding
`CONFIG_DISPLAY=y` and `CONFIG_CHARACTER_FRAMEBUFFER=y` in
`boards/<board>.conf`.

## Wiring (T3-S3 and a SparkFun MAX3232 breakout)

| From | To |
|---|---|
| T3-S3 3V3 | breakout 3V-5.5V |
| T3-S3 GND | breakout GND |
| T3-S3 GPIO43 (TX) | breakout T1IN |
| T3-S3 GPIO44 (RX) | breakout R1OUT |
| breakout T1OUT | RJ45 pin 6 (SP PRO RXD) |
| breakout R1IN | RJ45 pin 3 (SP PRO TXD) |
| breakout GND | RJ45 pin 4 (GND) |

RJ45 pin 1 carries 12 V and stays unconnected. Check the breakout's labels
against its silkscreen. Before connecting the inverter, jumper T1OUT to
R1IN and run `sppro probe`. It answers `loopback` when the bytes it sent
came back, `silent` when nothing did, and `inverter` once the SP PRO is
connected in place of the jumper.

The ESP32-S3 boot ROM prints on GPIO43 at every reset, so on the T3-S3 the
inverter receives a burst of bytes that are not a frame each time the board
restarts. The overlay explains how to move the link to other pins.

## Build and flash

From the `~/oglas` workspace, with the west environment active:

```
. ~/.venv/zephyr/bin/activate
cd ~/oglas/OGLAST2
west build -p -d build/sppro-monitor -b lilygo_t3s3/esp32s3/procpu \
    ~/sh3d/SPPro/samples/monitor
west flash -d build/sppro-monitor --esp-device /dev/ttyACM0
picocom -b 115200 /dev/ttyACM0
```

The sample's `CMakeLists.txt` adds this checkout of the library as the
`sppro` module, so no `west.yml` entry is needed.

## The screen

```
27.64V  100%      battery volts and state of charge
Chg   30.6A       battery current, charging or discharging
Batt  -846W       steps through battery, AC source and load every 3 s
ok        3s      link state, and the age of the reading
```

The current is battery power divided by battery volts. The power lines keep
the library's signs: battery power is negative while charging, and AC source
power is negative while importing.

The last line shows `ok`, `no link` (no reply, or not logged in yet),
`bad pw` (the inverter refused the password) or `error`. After a failed poll
the last good values stay on the screen and their age keeps counting, in
seconds up to 99, then minutes, then hours.

## Shell

| Command | Effect |
|---|---|
| `sppro show` | link state, last result, time since the last reply, counters |
| `sppro probe` | check the wiring: `silent`, `loopback` or `inverter` |
| `sppro login` | log in with the current password |
| `sppro password "<text>"` | set the password and log in, reporting accepted or rejected |
| `sppro password default` | go back to `Selectronic SP PRO` |
| `sppro scales` | the scale factors from the last login |
| `sppro read [name]` | one register, or all of them |
| `sppro dump <address> [words]` | raw words in hex, 8 per query |

In this sample a password set from the shell lasts until the next reset.
An application stores it by registering `sppro_zephyr_on_password()`, as
the OGLAST2 behaviour does. A refused
password is not retried: the sample waits for `sppro password` or
`sppro login`.
