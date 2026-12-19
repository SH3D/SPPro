# SP PRO serial protocol

This documents the Selectronic SP PRO serial "memory" protocol as implemented in
`src/sppro_core.c`. It is a **port of the open-source Python project
[neerolyte/selpi](https://github.com/neerolyte/selpi)** (`memory/*.py`), cross-checked
against the Go project [angus-g/splink-influx](https://github.com/angus-g/splink-influx).

## Physical layer

| Setting | Value |
|---|---|
| Interface | **RS-232** (not RS-485), DB9 or RJ45 jack on the SP PRO |
| Baud | **57600** (Port 1; Port 2 defaults to 9600) |
| Framing | 8 data bits, no parity, 1 stop bit (8N1) |
| Flow control | none |

See [HARDWARE.md](HARDWARE.md) for pinout and ESP32 wiring.

## Frames

All multi-byte fields are **little-endian**. A frame is built from an 8-byte header:

```
byte 0      message type: 'Q' (0x51) query/read, or 'W' (0x57) write
byte 1      word count minus one (0x00 = 1 word, 0xff = 256 words)
bytes 2..5  memory address (uint32, little-endian)
bytes 6..7  CRC-16 over bytes 0..5  (little-endian)
```

### Query (read)
Request is just the 8-byte header. The response echoes those 8 bytes, appends the
requested data (`words * 2` bytes), then a final CRC-16 over the whole response:

```
request :  Q | len-1 | addr[4] | crc[2]
response:  Q | len-1 | addr[4] | crc[2] | data[words*2] | crc[2]
```

Worked example (documented in selpi) — read 1 word at `0xa000`:

```
request :  51 00 00 a0 00 00 9d 4b
response:  51 00 00 a0 00 00 9d 4b 01 00 d8 19   -> data word = 0x0001
```

### Write
Header (with its own CRC over bytes 0..5), then the data words, then a CRC-16 over the
whole message. The device echoes the entire request back to confirm:

```
request :  W | len-1 | addr[4] | crc[2] | data[words*2] | crc[2]
response:  <exact echo of the request>
```

### CRC-16

Reflected CRC-CCITT ("Kermit"): 256-entry table, init `0x0000`,
`crc = (crc >> 8) ^ table[(crc ^ byte) & 0xff]`, emitted little-endian. A received
frame is valid when the CRC computed over the **entire** message (data + trailing CRC)
equals `0`. Implemented as `sppro_crc16()`.

## Login (MD5 challenge / response)

Reading data registers requires authenticating first:

1. **Query** 8 words (16 bytes) at `0x1F0000` → challenge `seed`.
2. Build `md5( seed[16] + password_padded_to_32_bytes )`. The password is the SP PRO's
   serial-port password (default `Selectronic SP PRO`); it is padded/truncated to 32 bytes with
   **spaces**.
3. **Swap each adjacent byte pair** of the 16-byte digest (a Selectronic endianness
   quirk) → 16-byte response.
4. **Write** the 16-byte response back to `0x1F0000`.
5. **Query** 1 word at `0x1F0010`; value `1` means authenticated.

Pure helper: `sppro_login_response()`. Full handshake: `sppro_session_login()`.

## Scaling

Raw register words are integers; engineering units come from per-device scale factors
read once at startup from six consecutive words at `41000`:

| Address | Name |
|---|---|
| 41000 | CommonScaleForAcVolts |
| 41001 | CommonScaleForAcCurrent |
| 41002 | CommonScaleForDcVolts |
| 41003 | CommonScaleForDcCurrent |
| 41004 | CommonScaleForTemperature |
| 41005 | CommonScaleForInternalVoltages |

With `MAGIC = 32768.0` (from selpi `memory/converter.py`):

| Conversion | Formula |
|---|---|
| `ac_w` | `raw * AcVolts * AcCurrent / (MAGIC * 800)` |
| `ac_w_signed` | `raw * AcVolts * AcCurrent / (MAGIC * 100)` |
| `ac_wh` | `raw * 24 * AcVolts * AcCurrent / (MAGIC * 100)` |
| `dc_w` | `raw * DcVolts * DcCurrent / (MAGIC * 100)` |
| `dc_wh` | `raw * 24 * DcVolts * DcCurrent / (MAGIC * 100)` |
| `dc_v` | `raw * DcVolts / (MAGIC * 10)` |
| `temperature` | `raw * Temperature / MAGIC`, or NAN when raw is `0x7fff` (no sensor fitted) |
| `percent` | `raw / 256` |
| `shunt_name` | enum → string (`sppro_shunt_name`) |

## Register map

The curated subset shipped in `SPPRO_REGISTERS` (transcribed from selpi `memory/variable.py`):

| Name | Address | Type | Conversion | Units |
|---|---|---|---|---|
| BatteryVolts | 0xa05c | u16 | dc_v | V |
| BatteryTemperature | 0xa03c | u16 | temperature | C |
| DCBatteryPower | 0xa02f | s32 | dc_w | W |
| BattSocPercent | 41089 | u16 | percent | % |
| LoadAcPower | 41107 | u32 | ac_w | W |
| CombinedKacoAcPowerHiRes | 0xa3a8 | u32 | ac_w | W (AC solar) |
| ACGeneratorPower | 41098 | s16 | ac_w_signed | W |
| Shunt1Power / Shunt2Power | 0xa088 / 0xa089 | s16 | dc_w | W |
| Shunt1Name / Shunt2Name | 0xc109 / 0xc10a | s16 | shunt_name | — |
| DCkWhInToday / DCkWhOutToday | 41135 / 41137 | u32 | dc_wh | Wh |
| BattInkWhTotalAcc / BattOutkWhTotalAcc | 41354 / 41381 | u32 | dc_wh | Wh |
| ACLoadkWhTotalAcc | 41438 | u32 | ac_wh | Wh |
| TotalKacokWhTotalAcc | 41519 | u32 | ac_wh | Wh |

selpi's `memory/variable.py` lists many more accumulators (7/30/365-day, yearly,
resettable); add rows to `SPPRO_REGISTERS` as needed — the table is the single source
of truth and decoding is data-driven.

## Candidate registers from the 2026-12-17 scan

Unverified. `sppro-dump` read `0xa000` to `0xa3ff` three times over about
40 seconds on a 24 V unit that was charging at about 846 W from the AC
source, with about 55 W of load and the battery at 26.44 V. Of 1,024 words,
361 were non-zero and 50 changed between the reads. The captures are in
`extras/captures/`. The scaling in each row is a guess that gives a
believable value; none has been checked against SP LINK or a second
inverter state.

| Address | Raw | Guess | Scaled |
|---|---|---|---|
| 0xa090 | 14565 | AC volts, one side. `raw * AcVolts / (MAGIC * 10)` | 235.6 V |
| 0xa095 | 14614 | AC volts, other side. Same formula | 236.4 V |
| 0xa0ad | 15142 | a third AC voltage. Same formula | 244.9 V |
| 0xa08d | 4995 | frequency, 0.01 Hz | 49.95 Hz |
| 0xa091 | 499 to 501 | frequency, 0.1 Hz | 50.0 Hz |
| 0xa084 | 436 | battery charge current, positive into the battery. `raw * DcCurrent / (MAGIC * 10)` | 31.9 A |
| 0xa083 | -417 | signed DC current. Same formula | -30.5 A |
| 0xa02e, 0xa05b | 8259, 8252 | battery volts, same value as BatteryVolts at 0xa05c | 26.4 V |
| 0xa037, 0xa038 | 2540, 2510 | internal temperatures. `raw * Temperature / MAGIC` | 41.1 C, 40.6 C |
| 0xa03b, 0xa03d, 0xa03e | 2120, 1590, 2339 | internal temperatures. Same formula | 34.3 C, 25.7 C, 37.8 C |
| 0xa046 | 2705 | internal temperature. Same formula | 43.7 C |

31.9 A at 26.44 V is 843 W, which agrees with the 846 W the known
`DCBatteryPower` register gave at the same moment. The temperature guesses
sit in the same block as `BatteryTemperature` (0xa03c).

Other words that changed and are not yet explained include 0xa012, 0xa013,
0xa058, 0xa082, 0xa08c, 0xa08e, 0xa097, 0xa2f9, 0xa2fb, 0xa31c and 0xa386.
Several known values also appear a second time at other addresses (state
of charge at 0xa0e6 and 0xa31d, AC source power at 0xa0ab and 0xa0e9).

Two things the scan showed about the protocol:

- The word at `0xa000` reads `0xffff` before login and `0x0001` after it.
  The `0x0001` matches selpi's documented example.
- A query for more than one word starting at `0xa000` fails, while a
  one-word query there works and multi-word queries from `0xa002` onwards
  work. The failing reply has not been captured yet.

## Charge cycle seen in the overnight series

`extras/captures/2026-12-17-overnight-series.tar.gz` holds 719 snapshots of
`0xa000` to `0xa3ff`, one a minute from 18:55 on 2026-12-17 to 06:54 the
next morning, while the inverter charged a 24 V battery from the AC source.
The battery charged at a steady 32 A until 00:42 and reached 27.97 V. The
inverter then ran six cycles, each about 35 minutes long with a lower
current than the one before, and from 04:11 held the battery at 27.68 V
and 100 % state of charge.

These words changed with the cycle. Their meanings are not verified.

| Address | Behaviour | Probable meaning |
|---|---|---|
| `0xa045` | 0 while charging at full current, then 1, 2 and 3 in order, and back to 0 for each new cycle. It stayed at 3 from 04:11 | charge stage |
| `0xa102` | 4 when `0xa045` is 0, 1 when it is 1, otherwise 0 | a stage flag |
| `0xa101` | 1 only while `0xa045` is 2 | a stage flag |
| `0xa047` | 0 until 01:00, then 1 | unknown |
| `0xa020`, `0xa049` | equal to each other. 1950 at the start, 21 lower after each cycle, 1824 at the end | a limit or target that steps down each cycle |
| `0xa0c0`, `0xa0c1` | each rises by 1 a minute, and both went to 0 at 01:00 | minute counters |
| `0xa084` | 32.0 A at the start, falling to 12.8 A by the end | battery charge current, as in the table above |
| `0xa083` | -30.6 A at the start. Multiplied by battery volts it differs from `DCBatteryPower` by 38 W on average over the series, which is the size of the `Shunt1Power` reading | a signed DC current, negative while charging. Whether it is the battery's or the inverter's is open |
| `0xa037`, `0xa03d` | 44 C and 36 C at full current, 32 C and 30 C at the end | internal temperatures |

## Credits

- [neerolyte/selpi](https://github.com/neerolyte/selpi) — primary reference (MIT-style, see repo).
- [angus-g/splink-influx](https://github.com/angus-g/splink-influx) — independent confirmation.
