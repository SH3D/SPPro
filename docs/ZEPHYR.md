# Next steps: SPPro as a Zephyr module in OGLAST2

Written 2026-11-30 as a plan. Steps 1 to 3 were built on 2026-12-19 and are
described in "What is built" below; the rest is still a plan. The model to
copy is
VictronBLE: one repo that serves PlatformIO and Arduino through `library.json`
and Zephyr through `zephyr/module.yml`, pinned by tag in OGLAST2's `west.yml`
and used by one behaviour in `app/sensor`. The second reference is OGLAST2's
`modbus` behaviour, which already publishes inverters as subject stations.

Items marked **open** need a decision or a bench result before the step they
sit in can be finished.

## What is built (2026-12-19)

| Piece | Where |
|---|---|
| Module glue | `zephyr/module.yml`, root `CMakeLists.txt`, root `Kconfig` (`CONFIG_SPPRO`) |
| Session for Zephyr | `zephyr/include/sppro_zephyr.h`, `zephyr/src/sppro_zephyr.c` |
| Shell command | `zephyr/src/sppro_shell.c` (`CONFIG_SPPRO_SHELL`) |
| Sample | `samples/monitor`, for the LilyGO T3-S3 with its OLED and for the ESP32-S3-DevKitC |
| Test | `tests/glue`, 9 cases on `native_sim` against a fake inverter |

Differences from the plan below:

- The Zephyr sources are in `zephyr/` and not in `src/`, because PlatformIO
  and the Arduino IDE compile every file in `src/`.
- The core header is now `sppro_core.h` and the core source
  `sppro_core.c`, which removes the clash with `Sppro.h`.
  `SPPRO_MAX_WORDS` can be set by the build, and Kconfig sets it to 16.
- The session checks the login at the start of each poll by reading the
  status word at 0x1f0010 (`sppro_zephyr_ensure()`), as the soak tool does,
  and logs in again when it is not 1. It also logs in again after 3 failed
  queries in a row. A refused password is not retried.
- `sppro probe` was added to the shell. It reports `silent`, `loopback` or
  `inverter`, for checking a level shifter with a jumper before the inverter
  is connected.
- The shell's `sppro password` keeps the password until reset. Storing it
  stays with the OGLAST2 behaviour (step 5).
- The library version is 0.2.0 in `library.json` and `library.properties`,
  tagged v0.2.0 on 2026-12-20 after the run on real hardware.

Built and tested on Zephyr v4.5.0 from the `~/oglas` workspace. The sample
ran on a LilyGO T3-S3 with a SparkFun MAX3232 breakout on 2026-12-19:
`sppro probe` reported `loopback` at the TTL pins and through the level
shifter, and connected to the 24 V bench SP PRO it logged in and showed live
values on the OLED.

Added 2026-12-20 for the OGLAST2 behaviour: `sppro_zephyr_on_password()`,
which an application registers to store the password when the shell changes
it, and an extensible shell set, so an application adds its own subcommands
with `SHELL_SUBCMD_ADD((sppro), ...)`. The behaviour itself (step 5) is
written in OGLAST2 as `app/sensor` variant `sppro`, documented in OGLAST2
`docs/SPPRO.md`. It uses existing codec fields only and publishes on the
node's own station, so one node reads one inverter and the identity is the
node's. It ran on a T3-S3 against the bench inverter on 2026-12-20, and
OGLAST2's `west.yml` pins this repo at v0.2.0.

## 0. Before any Zephyr work

`extras/build/sppro-probe` passed all five steps against a 24 V SP PRO on
2026-12-17. The run is recorded in [`BRINGUP.md`](BRINGUP.md).

1. Done: the probe logs in and reads every mapped register.
2. Compare the decoded registers, and their signs, with the inverter's own
   display or SP LINK.
3. Leave the probe running for some hours and note whether the login
   expires, and what a query returns after it does. **open**
4. Find out whether the SP PRO serial number can be read over this protocol.
   The register table has no row for it. **open**

Steps 3 and 4 decide parts of the design below, so they are worth doing with
the USB adapter before any firmware is written.

## 1. Make this repo a Zephyr module

Three new files, the same shape as VictronBLE:

| File | Content |
|---|---|
| `zephyr/module.yml` | `name: sppro`, `build: { cmake: ., kconfig: Kconfig }` |
| `CMakeLists.txt` (repo root) | Inside `if(CONFIG_SPPRO)`: `zephyr_library()`, sources `src/sppro.c`, `src/md5.c` and the Zephyr glue, `zephyr_include_directories(src)` |
| `Kconfig` (repo root) | `menuconfig SPPRO` and the options listed in step 2 |

PlatformIO and the Arduino IDE read `library.json` and `library.properties`
and ignore all three files.

Two things in `src/` to settle while doing this:

- `src/Sppro.h` (the C++ wrapper) and `src/sppro.h` (the C core) differ only
  in case. Both are on the include path once `src` is exported, and a
  case-insensitive filesystem cannot hold both. Renaming the core header (for
  example to `sppro_core.h`, as VictronBLE did in 0.7.1) fixes it and is a
  breaking change for anyone including it, so do it before the first tag.
- `SPPRO_MAX_FRAME` (522) and `SPPRO_MAX_WORDS` (256) are plain `#define`s.
  `sppro_session_write()` puts two `SPPRO_MAX_FRAME` buffers on the stack and
  `sppro_session_query()` one. The largest read the library itself makes is
  8 words. Wrap both in `#ifndef` so the Zephyr build can set a smaller
  limit from Kconfig, and size the polling thread's stack from that.

The bundled MD5 keeps its `sppro_` prefix and stays the default. It is used
once per login, so there is no reason to pull in mbedTLS for it.

## 2. Zephyr glue: UART transport

New files `src/sppro_zephyr.c` and `src/sppro_zephyr.h`, built only under
Zephyr. They provide a `sppro_transport_t` over a UART device that the
application passes in:

```c
int sppro_zephyr_init(struct sppro_zephyr *sp, const struct device *uart);
const sppro_transport_t *sppro_zephyr_transport(struct sppro_zephyr *sp);
```

The application picks the UART in its overlay (a `DT_ALIAS` or a chosen
node) and sets `current-speed = <57600>`. A dedicated devicetree binding is
not needed for one UART with fixed 8N1 settings.

What the glue has to handle that the Linux host tool gets from termios:

- **Timed reads.** `read_exact()` in the core gives up after 100 reads that
  return 0, so the read callback must block for a short, fixed time. Use the
  interrupt-driven UART API (`CONFIG_UART_INTERRUPT_DRIVEN`), copy received
  bytes into a ring buffer in the ISR, and have the callback wait on a
  semaphore for about 20 ms. That gives a 2 second reply timeout, the same
  as the probe. The interrupt-driven API is available on both the nRF52840
  and the ESP32 parts in the fleet.
- **Resync.** After a timeout or a CRC failure there can be late bytes
  still in the buffer, and the core has no flush call. The protocol is
  strictly request then reply, so the glue can empty the ring buffer at the
  start of every write. That needs no change to `sppro_transport_t`.
- **Re-login.** Wrap the session calls so that a failed read triggers one
  login and one retry. The exact trigger depends on the answer to step 0.3.
- **Locking.** One mutex around each request and reply, so the shell and
  the polling thread can share the port.

Kconfig options: `SPPRO`, `SPPRO_MAX_WORDS`, `SPPRO_READ_TIMEOUT_MS`,
`SPPRO_RX_BUF_SIZE`, `SPPRO_SHELL`, and the standard log level template.

`SPPRO_SHELL` adds an `sppro` shell command with `probe`, `login`, `scales`,
`read <name>` and `dump`. It is the on-target equivalent of `sppro-probe`
and is how a node gets commissioned over the BLE shell.

The core does its scaling in `double`. On the Cortex-M4F and the ESP32 parts
that is software floating point, which is acceptable for a dozen conversions
every few seconds.

## 3. Tests and a sample in this repo

- `tests/fake/`: a twister `native_sim` test. A fake SP PRO sits behind the
  transport callbacks, answers the login challenge and serves registers from
  a table. Cases: login accepted, login rejected, a short reply, a bad CRC
  followed by a good reply (resync), and a session that needs re-login.
  The existing host tests in `extras/tests` stay as they are.
- `samples/monitor/`: logs in and prints the dashboard values on a board
  with a spare UART. This is the first thing to flash once the MAX3232
  arrives, before OGLAST2 is involved.

Then tag the repo (`v0.2.0`, with `library.json` and `library.properties`
bumped to match) so OGLAST2 can pin it.

## 4. Hardware for the node

Decided 2026-12-17: a generic MAX3232 breakout between the node's UART and
the SP PRO. RAK WisBlock has an RS485 module (the RAK5802 on the modbus
node) and no RS-232 one, and the Seeed Grove RS232 board is the same
MAX3232 circuit with a connector that is not needed here.

Five connections on the node side and three on the inverter side:

| Node side | MAX3232 breakout | Inverter side |
|---|---|---|
| 3.3 V | VCC | |
| GND | GND | RJ45 pin 4 (isolated 0 V) |
| UART TX | T1IN, driving T1OUT | RJ45 pin 6 (SP PRO RXD) |
| UART RX | R1OUT, fed from R1IN | RJ45 pin 3 (SP PRO TXD) |

Points to check when buying and wiring:

- The part must be a MAX3232 (or SP3232), which runs from 3.3 V. A MAX232
  is a 5 V part and will not work from the node's 3.3 V rail.
- Power it from 3.3 V and not 5 V. Its logic output follows its supply, and
  neither the ESP32 nor the nRF52840 tolerates 5 V on an input.
- The TX and RX labels on these breakouts are not consistent between
  makers. Before connecting the inverter, short the two RS-232 side data
  pins together and check that bytes sent from the node's UART come back,
  as was done for the USB adapter in [`BRINGUP.md`](BRINGUP.md).
- A breakout with a female DB9 normally transmits on DB9 pin 2 and receives
  on pin 3, which is the reverse of the USB adapter. The lead made for the
  USB adapter will therefore not suit it.
- No isolation is needed on the node side. The SP PRO port is already
  isolated (the board marks its ground `0V_ISO`).

**open**: which board. The candidates are a RAK4631 on a RAK19007 base with
the breakout on Serial1 (`uart1`, the same pins the `modbus` overlay uses),
which keeps one MCU family for the mains-powered inverter nodes, or an
ESP32 fleet board (Heltec WiFi LoRa 32 V3 or XIAO ESP32-S3).

**open**: power. RJ45 pin 1 on the SP PRO supplies isolated 12 V at up to
1 A, which could power the node through a buck converter. Using it ties the
node's ground to the isolated serial ground only, which keeps the node
floating relative to the rest of the inverter.

## 5. OGLAST2: manifest and behaviour

In `west.yml`, alongside VictronBLE:

```yaml
    - name: SPPro
      remote: sh3d
      revision: v0.2.0
      path: modules/lib/sppro
```

For local work before the tag exists, build with
`-DZEPHYR_EXTRA_MODULES=$HOME/sh3d/SPPro`.

In `app/sensor`, the same set of pieces every behaviour has:

| Piece | Notes |
|---|---|
| `Kconfig` | `OGLAS_BEHAVIOUR_SPPRO`, `depends on OGLAS_BINARY && SPPRO`, plus poll and stale periods |
| `src/behaviours/sppro.c`, `sppro.h` | `sppro_start()`, called from `main.c` where `modbus_start()` is |
| `CMakeLists.txt` | one `target_sources_ifdef` line |
| `variants/sppro.conf` | `CONFIG_SPPRO=y`, the behaviour, always awake, no low-battery gate, BLE shell block copied from `modbus.conf` |
| `variants/sppro.overlay` | enables the UART at 57600 for the chosen board |
| `sample.yaml` | a build-only entry so CI compiles the variant |

The behaviour itself follows `modbus.c`:

- A thread polls the live registers every 10 seconds into an
  `<oglas/window.h>` window, and reads the energy accumulators once per
  publish.
- Each `node set interval` it publishes the SP PRO as a subject station,
  separate from the node's own station.
- An `info` frame goes out on first publish and every 6 hours with
  `longid`, `name`, `type=sppro`, `prov`, `vendor=Selectronic`, `model`
  and `sn`.
- The serial-port password is runtime config, set over the BLE shell. See
  "Setting the serial password" below.
- A watchdog channel is fed on every reply, as in `modbus.c`.

### Setting the serial password

The password is a per-site value. A node cannot read an inverter whose
password has been changed until it is given the new one, and there is no
way to recover a lost password short of a factory reset of the inverter
([`BRINGUP.md`](BRINGUP.md), "Passwords"). So it has to be settable in the
field without a cable, through the same BLE shell (`lib/oglas-blesh`, the
full shell over NUS) that the modbus and victron variants already use.

| Command | Effect |
|---|---|
| `sppro password "<text>"` | stores the password and logs in with it straight away, reporting accepted or rejected |
| `sppro password default` | goes back to `Selectronic SP PRO` |
| `sppro show` | link state, last login result, time of last good read. Says whether a custom password is set and never prints it |

Details that matter:

- The default is `Selectronic SP PRO` (a Kconfig string), so a node on an
  inverter with factory settings needs no setup. A blank password was
  rejected by the bench unit.
- The default contains spaces, and so may a site password. The Zephyr shell
  takes a quoted argument, and the command should reject input that arrives
  as more than one argument so a missing quote is reported and not stored
  as a truncated password.
- Maximum 32 characters, which is the length the login hash pads to.
- Stored with the settings subsystem under `sppro/password`, the way
  `victron.c` stores its charger keys.
- Applying it live matters: the installer is standing at the inverter with
  a phone and needs to see "accepted" before closing the box.
- A rejected login must not be retried in a loop. After one rejection the
  behaviour waits for a new password or a long back-off, because it is not
  known how the inverter treats repeated failures.
- The BLE shell is open unless a `pin` is set (OGLAST2 `docs/SHELL.md`).
  The serial password gives access to an inverter's settings from SP LINK,
  so a node on an SP PRO should have a `pin` set, and the password is
  write-only from the shell for the same reason.

The node uses the password only to log in and read. It sends no other
write to the inverter.

**open**: the subject station's LongID. The modbus behaviour hashes
`<family>:<serial>`. If step 0.4 finds a serial number, use the same recipe
with family `sppro`. If it does not, the identity has to come from a
configured value, and that choice belongs in OGLAS `docs/IDENTITY.md`.

## 6. Codec fields

Proposed mapping from the register table to existing OGLAS keys:

| SP PRO register | Key | Fit |
|---|---|---|
| BatteryVolts | `batt` (U16, 2 dp) | fits |
| BattSocPercent | `soc` (U8, 0 dp) | fits, loses the fraction |
| BatteryTemperature | `temp` (I16, 1 dp) | fits |
| LoadAcPower | `load_w` (I32) | fits |
| ACGeneratorPower | `grid_w` (I32) | fits if the AC source is the grid. **open** for a generator site, and the sign convention needs checking against Cloud's `classify.rs` |
| CombinedKacoAcPowerHiRes | `ac_w` (I32) | fits as AC-coupled solar production |
| DCBatteryPower | none | signed, and `dc_w` is U32. Needs a new row |
| Shunt1Power, Shunt2Power | none | need new rows, or stay unpublished |
| DCkWhInToday, DCkWhOutToday | none | `e_day` is a single production counter. Need new rows |
| ACLoadkWhTotalAcc | none | needs a new row |
| TotalKacokWhTotalAcc | `e_tot` (U32, Wh) | fits as lifetime solar production |

Candidates from the register scans, not yet in `SPPRO_REGISTERS` (addresses
and guessed scaling in [PROTOCOL.md](PROTOCOL.md), "Candidate registers"):

| Candidate | Key | Fit |
|---|---|---|
| AC volts, 0xa090 and 0xa095 | `v_l1`, `v_l2` (U16, 1 dp) | fits once it is known which is the AC source and which the inverter output |
| Frequency, 0xa08d | `hz` (U16, 2 dp) | fits |
| Charge stage, 0xa045 | `inv_st` (U8) | fits once the values are understood |
| Internal temperatures, 0xa037 to 0xa046 | none | a new row carrying the highest of them, for alerting on an inverter running hot without knowing which sensor is which |

On the bench unit Shunt1 is named "Solar", so Shunt1Power could go out as
`dc_w` (U32) once its sign while producing is known. The candidate list as
it stands for the OGLAST2 behaviour, with blockers, is in OGLAST2
`docs/SPPRO.md`, "Candidates for later" (2026-12-21).

New rows go into OGLAS `src/oglas_fields.def`, the codec gets a new tag, and
the pin in OGLAST2's `west.yml` moves in the same commit as the behaviour
that references the new `OGLAS_FID_*` names. A first version can ship using
only the rows marked "fits" and add the rest later, because new ids are
additive.

## 7. OGLAST2 tests and docs

- `tests/oglas-sppro`: `native_sim`, the behaviour's publish logic against
  the fake SP PRO from step 3 (field mapping, window mean, stale handling,
  LongID against a reference value).
- `docs/INVERTERS.md`: a Selectronic SP PRO section (RS-232, 57600 8N1,
  serial-port password, what is read).
- `docs/SPPRO.md` for the behaviour, a row in `docs/README.md`, a
  `CHANGELOG.md` entry and an `app/sensor/VERSION` bump.

## Order of work

1. Step 0 on the bench with the USB adapter.
2. Steps 1 to 3 in this repo, tested on `native_sim`.
3. `samples/monitor` on real hardware once the MAX3232 is wired.
4. Tag, then steps 5 and 7 in OGLAST2 using only existing codec keys.
5. Step 6 new rows in the codec, then the pin move and the remaining
   fields.
