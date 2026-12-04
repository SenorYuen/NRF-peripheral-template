# MAX3010x I2C + SPI logger for two nRF54LM20 DKs

Firmware for a **MAX30101 or MAX30102** pulse-ox module and a
**two-DK SPI master/slave pair**, running on Nordic **nRF54LM20
Development Kits** under **Zephyr**. It demonstrates both buses in a
single codebase:

| Bus | DK | Role | Driver layer |
|-----|----|------|-------------|
| I2C (TWIM21) | DK A | Reads MAX30101/102 sensor | In-tree `maxim,max30101` sensor driver |
| SPI (SPIM22) | DK A | SPI master — drives clock, initiates transactions | Raw `spi_transceive_dt()` in `spi_tour.c` |
| SPI (SPIS22) | DK B | SPI slave — waits, responds | Raw `spi_transceive()` in `spi_slave.c` |

Both DKs are the same hardware. One conf fragment flips the role at
build time — no hardware changes needed.

> **The MAX30101 is optional.** DK A detects the sensor at boot. If it
> is not wired, DK A automatically falls back to **SPI-only mode**: the
> SPI master loop still runs and exercises the two-DK link. Wire the
> sensor later and it is used automatically on the next boot — no
> reflash or code change needed.

If you are coming from the **Arduino IDE on an ESP32**, start here:

1. [Wire the two DKs together](#wiring) (the sensor can come later)
2. [Build and flash both images](#build-modes)
3. [Arduino → Zephyr, I2C vs SPI](docs/arduino-to-zephyr-i2c-spi.md)
4. [RTT details](docs/rtt-logging.md)
5. [Adding new peripherals — GPIO, I2C, SPI](docs/adding-peripherals.md)

Then read `main.c`, `i2c_tour.c`, `spi_tour.c`, `spi_slave.c`, and
`boards/nrf54lm20dk_nrf54lm20b_cpuapp.overlay` in that order. The
comments are the rest of the tutorial.

---

## What it does

**DK A** (SPI master, MAX30101 optional):

**Without MAX30101 wired (SPI-only mode — works out of the box):**
1. Detects that the sensor is absent, logs a warning, and continues.
2. Sends a 32-byte SPI transaction to DK B every 40 ms.
3. Validates DK B's response frame and logs a counter. LED0 blinks each loop.

**With MAX30101 wired (full mode):**
1. Reads `PART_ID` from the MAX30101 with the raw I2C API — the same
   calls an in-tree Zephyr driver uses internally.
2. Polls `sensor_sample_fetch` / `sensor_channel_get` for **RED** and
   **IR** 18-bit ADC counts.
3. After each sensor sample, sends a 32-byte SPI transaction to DK B
   and validates the response.
4. Logs everything over SEGGER RTT. LED0 blinks once per sample.

**DK B** (SPI slave — always the same regardless of DK A's sensor state):

1. Arms the SPIS peripheral and drives the READY pin HIGH.
2. Blocks in `spi_transceive()` until DK A asserts CS and clocks the
   transaction.
3. Simultaneously sends back a fixed response frame (counter + 0xA5
   sensor ID + status 0x01 + pattern bytes).
4. Logs the received command over RTT. LED0 blinks on each transaction.

Neither DK computes BPM or SpO₂. Those are DSP on top of this stream.
MAX30100 is a different register map — if `PART_ID` is `0x11` the app
stops and tells you.

---

## Hardware

| Item | Qty | Notes |
| --- | --- | --- |
| nRF54LM20 DK (PCA10184) **or** nRF54L15 DK | **2** | One per role. Both use IMCU USB for flashing and RTT. Mix-and-match is fine — the boards are 1.8 V I/O and wire directly to each other. |
| MAX30101 or MAX30102 module | 1 | Wired to DK A only. I2C address `0x57`. Prefer a **1.8 V** module. |
| Dupont wires | ~15 | DKs are not Arduino-header compatible — use the P2 labelled pads. |

> **Voltage:** All DK variants run at **1.8 V I/O** on the P2 header. No level
> shifter is needed. Any two nRF54 DKs wire directly to each other.

> **nRF54L15 users:** Pin numbers on the DK header differ from the nRF54LM20
> (the L15 DK reserves some P1 pins for its console UART and buttons).
> A ready-to-use overlay is provided. See the
> [full pin comparison →](docs/wiring-nrf54lm20dk.md#3-nrf54l15-dk-pin-mapping)

---

## Wiring

### I2C — MAX30101/102 to DK A (header P2)

| MAX3010x pin | DK A P2 | Notes |
| --- | --- | --- |
| SDA | **P1.12** | Overlay: `NRF_PSEL(TWIM_SDA, 1, 12)` |
| SCL | **P1.13** | Overlay: `NRF_PSEL(TWIM_SCL, 1, 13)` — required for TWIM |
| INT | **P1.14** | Optional. Only needed for trigger mode. |
| GND | P7 pin 2 | Common ground |
| VDD (1.8 V) | VDD_NRF / P14 nRF side | The 1.8 V I/O rail on the DK |
| VLED+ / VIN | P7 pin 1 (5 V) | Only if the breakout has its own 1.8 V LDO |

Do **not** apply 3.3 V pull-ups to SDA/SCL. The DK defaults to 1.8 V I/O.

### SPI — DK A (master) to DK B (slave)

Wire the two DKs **directly** — same 1.8 V rail, no level shifter needed.

**nRF54LM20 DK:**

| Signal | DK A P2 (master) | DK B P2 (slave) | Direction |
| --- | --- | --- | --- |
| MOSI | **P1.04** | **P1.04** | A → B |
| MISO | **P1.05** | **P1.05** | B → A |
| SCK  | **P1.06** | **P1.06** | A → B |
| CS   | **P1.07** | **P1.07** | A → B |
| READY| **P1.03** (input) | **P1.03** (output) | B → A |
| GND  | P7 pin 2 | P7 pin 2 | tie together |

**nRF54L15 DK** (different pins — see [full comparison](docs/wiring-nrf54lm20dk.md#3-nrf54l15-dk-pin-mapping)):

| Signal | DK A P2 (master) | DK B P2 (slave) | Direction |
| --- | --- | --- | --- |
| MOSI | **P1.06** | **P1.06** | A → B |
| MISO | **P1.07** | **P1.07** | B → A |
| SCK  | **P1.11** | **P1.11** | A → B |
| CS   | **P1.10** | **P1.10** | A → B |
| READY| **P1.09** (input) | **P1.09** (output) | B → A |
| GND  | P7 pin 2 | P7 pin 2 | tie together |

> **READY** is the only pin that changes *direction* between the two DKs.
> DK B drives it HIGH just before entering `spi_transceive()`. DK A polls
> it and starts the transfer only after it goes HIGH. Same wire, opposite
> GPIO direction — no overlay change needed.

> **CS** is handled automatically by the SPIM hardware on DK A
> (via `cs-gpios` in the overlay) and by the SPIS hardware on DK B
> (via `SPIS_CSN` in pinctrl). Neither side needs manual `gpio_pin_set()`.

Full wiring details, troubleshooting, and pin-to-connector mapping:
[docs/wiring-nrf54lm20dk.md](docs/wiring-nrf54lm20dk.md)

---

## SDK requirement

nRF Connect SDK **v3.2.1 or newer** (or Zephyr with `nrf54lm20dk` plus
the CATIE MAX30101 binding that has `acq-mode`).

Board targets:

| Target | When |
| --- | --- |
| `nrf54lm20dk/nrf54lm20b/cpuapp` | Current SDK, real SoC on the DK |
| `nrf54lm20dk/nrf54lm20a/cpuapp` | Older SDK that only listed the A emulation target |

Both overlays in `boards/` are identical pinouts.

---

## Build modes

There are two firmware images, one per DK:

| Image | Role | Conf fragment | Extra overlay |
|-------|------|---------------|---------------|
| **DK A** | SPI master + I2C sensor | `prj_spi_master.conf` | _(none)_ |
| **DK B** | SPI slave | `prj_spi_slave.conf` | `boards/spi_role_slave.overlay` |

Each builds into its own output directory so both binaries coexist.
Flash independently by naming the directory with `-d`.

### nRF Connect for VS Code

1. Open this folder. Reload the window if the app does not appear in the nRF Connect panel.
2. Click **Add Build Configuration** — do this **twice**, once per DK.
3. Board: `nrf54lm20dk/nrf54lm20b/cpuapp` (or `nrf54lm20a/cpuapp`) for both.
4. Under **Extra CMake arguments** enter **one argument only** per config:
   - **DK A:** `-DSPI_ROLE=master`
   - **DK B:** `-DSPI_ROLE=slave`
5. Name them `dka_master` and `dkb_slave`.
6. Build each → Flash each (swap IMCU USB between DKs) → open **RTT Terminal**.

The conf file and overlay for each role are selected automatically inside
`CMakeLists.txt` based on the `SPI_ROLE` value — no need to pass multiple
arguments, which avoids quoting issues in the extension's argument field.

### Command line

```bash
# ── DK A: SPI master + MAX30101 sensor ───────────────────────────────────
west build -b nrf54lm20dk/nrf54lm20b/cpuapp -d build_dka -- -DSPI_ROLE=master
west flash -d build_dka          # connect DK A via IMCU USB first
west rtt   -d build_dka          # stream RTT from DK A

# ── DK B: SPI slave ──────────────────────────────────────────────────────
west build -b nrf54lm20dk/nrf54lm20b/cpuapp -d build_dkb -- -DSPI_ROLE=slave
west flash -d build_dkb          # connect DK B via IMCU USB first
west rtt   -d build_dkb          # stream RTT from DK B
```

> **Tip:** build both images first, then flash one at a time by swapping
> which DK is plugged in. The `-d` flag picks the binary — no rebuild needed.

Add `-p` for a pristine (clean) rebuild:
```bash
west build -p -b nrf54lm20dk/nrf54lm20b/cpuapp -d build_dka -- -DSPI_ROLE=master
```

If a DK reports readback protection:
```bash
west flash -d build_dka --recover
```

---

## Expected RTT output

### DK A (master) — SPI-only mode (no MAX30101 wired)

This is what you will see on first bring-up before the sensor is attached:

```
*** MAX3010x I2C + SPI master (DK A) on nrf54lm20dk ***
[00:00:00.xxx] <wrn> app: Sensor max30101@57 not ready — running SPI-only mode.
[00:00:00.xxx] <wrn> app: Check MAX30101 wiring / overlay if sensor data is needed.
[00:00:00.xxx] <inf> app: SPI warm-up: first transaction with DK B slave...
[00:00:00.xxx] <inf> app: SPI-only mode: sending counter frames to DK B every 40 ms.
[00:00:00.xxx] <inf> app: n=0  (no sensor — SPI-only mode)
[00:00:00.xxx] <inf> app: n=1  (no sensor — SPI-only mode)
```

> The `<wrn>` lines are **expected** when the sensor is not wired. They
> are not fatal — DK A immediately continues to the SPI master loop.

### DK A (master) — full mode (MAX30101 wired to I2C)

```
*** MAX3010x I2C + SPI master (DK A) on nrf54lm20dk ***
[00:00:00.xxx] <inf> app: Sensor ready: max30101@57
[00:00:00.xxx] <inf> i2c_tour: I2C tour: bus=i2c@c7000  7-bit address=0x57
[00:00:00.xxx] <inf> i2c_tour: PART_ID=0x15  REV_ID=0x..
[00:00:00.xxx] <inf> app: SPI warm-up: first transaction with DK B slave...
[00:00:00.xxx] <inf> app: Streaming RED + IR. Place a fingertip over the sensor.
[00:00:00.xxx] <inf> app: n=0  RED=.....  IR=.....
```

`PART_ID=0x15` = MAX30101 or MAX30102. A fingertip on the sensor should
move the RED/IR counts.

### DK B (slave) — same in both cases

```
*** SPI slave (DK B) on nrf54lm20dk ***
[00:00:00.xxx] <inf> spi_slave: SPI slave init: dev=spi@c8000 (nordic,nrf-spis)  ready_out=P1.03
[00:00:00.xxx] <inf> spi_slave: Waiting for DK A master transactions...
[00:00:00.xxx] <inf> spi_slave: --- Slave Transaction 0 ---
[00:00:00.xxx] <inf> spi_slave:   Received TEST command from master!
[00:00:00.xxx] <inf> spi_slave:   Master seq : 0
[00:00:00.xxx] <inf> spi_slave:   Slave  seq : 0
```

LED0 on DK B blinks on every completed transaction. If DK B logs nothing
after DK A starts, check the READY wire (P1.03) first.

---

## Troubleshooting

### I2C / MAX30101

| Symptom | Likely cause |
| --- | --- |
| Build error: unknown property `acq-mode` | NCS older than 3.2. Delete `acq-mode` / `smp-ave` / `smp-sr` / `led-pw` / `adc-rge` / `fifo-rollover-en` / `led-pa` from the overlay. |
| `<wrn> Sensor ... not ready — running SPI-only mode` | **Normal on first boot without sensor wired.** DK A still runs the SPI master loop. Wire the MAX30101 and reboot to enable sensor data. |
| `<err> Sensor ... is not ready` (old behaviour, should not appear) | Overlay not picked up (wrong board target), or TWIM init failed. |
| `PART_ID read failed` | NACK — check SDA=P1.12, SCL=P1.13, GND, and 1.8 V VDD. Scope SCL. |
| `PART_ID=0x11` | MAX30100 connected. This app targets MAX30101/102. |
| RED/IR stuck at 0 | LEDs not powered (`VLED+` / `VIN`), or finger not over photodiode. |

### SPI / DK B

| Symptom | Likely cause |
| --- | --- |
| `SPI bus ... not ready` on DK A | `CONFIG_SPI=y` missing or base overlay not applied. |
| `SPIS device ... not ready` on DK B | `spis_role_slave.overlay` not passed to build; or `spis22` node label differs in your NCS version — verify with `grep -r spis22 $ZEPHYR_BASE/dts/arm/nordic/`. |
| `Timeout waiting for READY` on DK A | P1.03 not wired between DKs; DK B not running or crashed. |
| `spi_transceive_dt failed` on DK A | MOSI/MISO/SCK/CS wiring error between the two DKs. |
| `Sensor ID: 0x00` / all zeros | MISO (P1.05) not connected between DKs. |
| `Pattern: MISMATCH` | Noise or frequency too high — lower `spi-max-frequency` in the overlay. |
| DK B never logs a transaction | READY wire (P1.03) not connected; DK A not running. |

### General

| Symptom | Likely cause |
| --- | --- |
| RTT Viewer shows nothing | Attach after flash. Device name `NRF54LM20B_M33`, IMCU USB port. See [docs/rtt-logging.md](docs/rtt-logging.md). |
| Build fails: missing binding for `vnd,spi-device` | NCS version lacks `dts/bindings/test/vnd,spi-device.yaml`. Change `compatible` to any string and suppress the DTS warning. |

---

## Project layout

```
CMakeLists.txt                   sources split by CONFIG_APP_SPI_ROLE_*
Kconfig                          APP_SPI_ROLE choice + per-role options
prj.conf                         base config (GPIO, RTT, stack size)
prj_spi_master.conf              Kconfig fragment — DK A (master role)
prj_spi_slave.conf               Kconfig fragment — DK B (slave role)

boards/
  nrf54lm20dk_nrf54lm20b_cpuapp.overlay   base pins: I2C + SPIM + SPIS pinctrl
  nrf54lm20dk_nrf54lm20a_cpuapp.overlay   same (older SDK target)
  spi_role_slave.overlay                  extra: enables SPIS, disables SPIM

main.c          single entry point for both images; role selected by #if
i2c_tour.c/.h   raw I2C register reads — DK A only  (Arduino Wire mapping)
spi_tour.c/.h   SPI master transactions — DK A only
spi_slave.c/.h  SPI slave service loop  — DK B only

docs/
  adding-peripherals.md         how to add GPIO input, I2C, or SPI devices
  wiring-nrf54lm20dk.md         I2C and two-DK SPI wiring tables
  arduino-to-zephyr-i2c-spi.md  side-by-side I2C vs SPI API comparison
  rtt-logging.md                SEGGER RTT setup and log format
```

---

## Tweaks worth making while you learn

### I2C (MAX30101 on DK A)
- Change `P1.12` / `P1.13` in the overlay and move the wires. Rebuild.
  Watch how **no C file changes**. That is the Devicetree lesson.
- Set `CONFIG_APP_I2C_TOUR=n` in `prj_spi_master.conf` to skip the raw
  register read and go straight to the sensor loop.
- Raise `led-pa` in the overlay (`[24 24 24]` is ~7 mA; `FF` is ~50 mA).
- Switch `acq-mode` from `"spo2"` to `"heart-rate"` (red LED only).
- Enable `CONFIG_MAX30101_TRIGGER_GLOBAL_THREAD=y` once INT is wired, then
  look at Zephyr's `samples/sensor/heart_rate`.

### SPI (two DKs)
- Increase `spi-max-frequency` in the overlay from 1 MHz to 4 MHz once
  1 MHz is confirmed working. DK B tolerates any rate — SPIS is clocked
  by the master.
- Change the MOSI/MISO/SCK pin numbers in the overlay pinctrl and move
  the wires. No C file changes — that is Devicetree at work.
- Replace the 1 ms polling loop in `wait_for_ready()` (`spi_tour.c`) with
  `gpio_add_callback()` for interrupt-driven READY detection.
- Try `spi_write_dt()` (TX only) or `spi_read_dt()` (RX only) on DK A to
  understand the difference between the three `spi_*_dt()` variants.
- Add a real sensor to DK B (another MAX30101 wired to DK B's I2C pins)
  and have it transmit live readings back to DK A over SPI.

---

## License

Apache-2.0, same as Zephyr.
