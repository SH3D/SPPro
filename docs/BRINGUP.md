# Bench bring-up with a USB to RS-232 adapter

How to get a first reply from a real SP PRO using a Linux machine, a USB to
RS-232 adapter and the `sppro-probe` tool. Written 2026-12-16. At that date
the probe had been run once against the inverter and received no bytes, and
the wiring had not yet been checked against the table below.

## The unit on the bench

- Selectronic SP PRO, 24 V, so an SPMC240 (3 kW) or SPMC241 (4.5 kW). There
  is no rating plate on the side to say which.
- Control board PB0029-003851 Rev 09, label "G3 CNTL 24V", serial 00151388.
- Series 1 or Series 2 is not yet known. A Series 2 has a USB socket beside
  the serial ports. A Series 1 has RS-232 only.
- The board marks both serial ports "WIRED AS DTE".

## What you need

- The Waveshare USB to RS-232 adapter (FTDI FT232R, serial `BG04PTDG`).
- A lead from the SP PRO RJ45 serial socket to the adapter's DB9, wired as
  below.
- This repo, a C compiler and `make`.

## Wiring: RJ45 to DB9

The SP PRO port and the USB adapter are both DTE, so the two data lines
cross over. A straight-through lead connects transmit to transmit and
nothing is received at either end.

| SP PRO RJ45 | Signal at the SP PRO | Adapter DB9 |
|---|---|---|
| pin 3 | TXD (data out) | pin 2 (RXD) |
| pin 6 | RXD (data in) | pin 3 (TXD) |
| pin 4 | GND (isolated 0 V) | pin 5 (GND) |

Leave the other RJ45 pins unconnected. Pin 1 carries 12 V.

The ground wire is required. The SP PRO serial ground is isolated from the
rest of the inverter, so without it the adapter has no reference.

The full RJ45 pinout is in [`HARDWARE.md`](HARDWARE.md).

## Set up the laptop

```sh
git clone https://gitea.sh3d.com.au/sh3d/SPPro.git
cd SPPro/extras
make test probe
```

`make test` runs the host unit tests and should end with `0 failures`.
`make probe` builds `build/sppro-probe`.

Plug in the adapter and find its device path:

```sh
ls -l /dev/serial/by-id/
```

Use the `by-id` path in the commands below. The `/dev/ttyUSB0` style numbers
change with the order adapters are plugged in, and a second USB serial
device on the same machine will take one of them.

If opening the port fails with "Permission denied", add yourself to the
group that owns it (`dialout` on Debian and Ubuntu), then log out and in:

```sh
sudo usermod -aG dialout $USER
```

## Run the probe and keep the output

The probe prints every byte sent and received, so piping it through `tee`
is the capture:

```sh
PORT=/dev/serial/by-id/usb-FTDI_FT232R_USB_UART_BG04PTDG-if00-port0
./build/sppro-probe $PORT 2>&1 | tee probe-$(date +%H%M%S).log
```

Options:

| Form | Use |
|---|---|
| `sppro-probe -b 9600 $PORT` | SP PRO Serial Port 2, which defaults to 9600. Port 1 defaults to 57600, which is the probe's default |
| `sppro-probe $PORT 'password'` | the inverter has a serial-port password. `SPPRO_PASSWORD` in the environment also works |
| `sppro-probe -q $PORT` | no hex trace after step 2 |

The only write the probe sends to the inverter is the login response.

## Test order

1. **Loopback.** With nothing plugged into the adapter, short DB9 pins 2
   and 3 and run the probe. Step 2 should say that only the 8 request bytes
   came back. That proves the adapter, the device path and the build.
2. **Inverter.** Remove the short and connect the three wires. Unplug
   anything in the SP PRO's USB socket: on a Series 2 the manual says USB
   and RS-232 cannot be used at the same time. Run the probe again.

## Reading the result

A good run goes through five steps and ends with `All steps passed.`

| Step | What it does |
|---|---|
| 1 | listens for one second and prints the modem lines |
| 2 | sends one query (1 word at `0xa000`) and prints the raw reply |
| 3 | logs in |
| 4 | reads the six scale factors |
| 5 | reads every mapped register, raw and scaled |

When it stops early:

| Output | Likely cause |
|---|---|
| step 2, `no reply within 2 seconds` | TXD and RXD not crossed, no ground, wrong SP PRO port, port disabled, or USB plugged into the inverter |
| step 2, `only the 8 request bytes came back` | adapter TX is reaching adapter RX. The loopback short is still fitted, or the lead loops back |
| step 2, `reply rejected` with garbled bytes | wrong baud rate. Try `-b 9600` |
| step 1, unsolicited bytes | something else is driving the line, or the baud rate is wrong |
| step 3, `login rejected` | the link works and the serial password is wrong |
| step 3, any other failure | the first query worked and a longer frame did not. Keep the log |

Once all steps pass, compare the step 5 values with the inverter's own
display, and note the result in the README's status section.

## If the probe still gets nothing

Connect with Selectronic's SP LINK on Windows through the same adapter and
lead. If SP LINK connects, the wiring and the port are good, and it will
show the model and series. If SP LINK also gets nothing, the fault is in
the lead or the port setup and not in this code.

SP LINK traffic can be captured for comparison. With SP LINK in a Windows
VM on a Linux host, give the VM a serial device backed by a pty and relay
it to the adapter with logging:

```sh
socat -x -v $PORT,b57600,raw,echo=0 PTY,link=/tmp/sppro-vm,raw,echo=0 2> splink-capture.log
```

The baud rate is fixed by that command, because a pty does not pass on the
speed Windows asks for. On a real Windows machine, a serial port monitor
that hooks the COM port driver does the same job.

A capture would answer three open questions from
[`ZEPHYR.md`](ZEPHYR.md): the exact login exchange, whether a serial number
can be read and from which address, and what happens when a session has
been idle.
