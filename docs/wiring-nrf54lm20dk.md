# Wiring Guide: nRF54LM20 DK (PCA10184)

This page covers both peripherals used in this project:

1. [MAX30101 / MAX30102 over I2C](#1-max30101--max30102-over-i2c)
2. [ESP32-C3 Supermini over SPI](#2-esp32-c3-supermini-over-spi)

---

## Voltage warning — read this first

The nRF54LM20 DK operates at **1.8 V I/O** by default on the P2 header.
The MAX30101 module (1.8 V variant) is fine. The **ESP32-C3 Supermini
runs at 3.3 V logic**, which is out of spec for the nRF GPIO inputs.

**You must use a bidirectional level shifter** (e.g. TXS0108E or a
BSS138 FET-based board) on all five SPI/READY lines between the nRF DK
and the ESP32-C3. Connecting 3.3 V directly to 1.8 V GPIO risks
permanent damage to the nRF SoC.

If you want to skip the level shifter during quick experiments, the
nRF54LM20 GPIO inputs have a threshold of ~1.17 V at 1.8 V VDD, so a
3.3 V HIGH will be recognised. However, it **still exceeds the absolute
maximum input voltage rating**. Proceed at your own risk.

---

## 1. MAX30101 / MAX30102 over I2C

### Pin table

| MAX3010x pin | nRF54LM20 DK P2 header | Notes |
|---|---|---|
| SDA | **P1.12** | Overlay: `NRF_PSEL(TWIM_SDA, 1, 12)` |
| SCL | **P1.13** | Overlay: `NRF_PSEL(TWIM_SCL, 1, 13)` |
| INT | **P1.14** | Optional. Wire only if you want trigger mode. |
| GND | **P7 pin 2** | Common ground |
| VDD (1.8 V) | **VDD_NRF** / P14 nRF side | The 1.8 V I/O rail on the DK |
| VLED+ / VIN | **P7 pin 1** (5 V) | Only if the breakout has its own 1.8 V LDO |

### Notes

- The DK's P2 header is **not** Arduino-compatible. Use Dupont jumper
  wires to reach the labelled pads.
- Pull-up resistors: the nRF TWIM (I2C master) driver enables internal
  pull-ups. External pull-ups to 1.8 V are not required for short wires.
  Add 4.7 kΩ external pull-ups if you see NACK errors on longer runs.
- I2C address: `0x57` (fixed on all MAX3010x variants). There is no
  address configuration jumper.
- Do **not** apply 3.3 V to the VDD pin. The nRF GPIO is 1.8 V; a 3.3 V
  pull-up on SDA/SCL would drive the line above the GPIO rating.
- If you have a 3.3 V module without a 1.8 V mode, power it from 3.3 V
  and use a bidirectional level shifter on SDA and SCL.

### Troubleshooting I2C

| Symptom | Likely cause |
|---|---|
| `I2C bus ... not ready` | `CONFIG_I2C=y` missing or overlay not applied |
| `PART_ID read failed` | NACK — wrong pin, missing GND, or voltage mismatch |
| `PART_ID=0x00` | MISO floating — SDA not pulled up |
| `PART_ID=0x11` | MAX30100 connected; different register map |
| I2C stuck / scoped noise | SCL not at 1.8 V, or pull-up too weak |

---

## 2. ESP32-C3 Supermini over SPI

The ESP32-C3 Supermini runs the companion Arduino firmware that makes it
act as an SPI slave. The nRF54LM20 is the **SPI master** (generates SCLK,
drives MOSI, controls CS).

### SPI mode

Both sides use **SPI Mode 0**: clock idle LOW, data sampled on the
**rising** edge. This is the Arduino default and matches the ESP32
firmware setting `SPI_MODE_USED = 0`.

### Pin table

| Signal | nRF54LM20 DK P2 | Level shifter | ESP32-C3 Supermini |
|--------|-----------------|---------------|--------------------|
| MOSI (master→slave) | **P1.04** | HV↔LV | **GPIO7** |
| MISO (slave→master) | **P1.05** | HV↔LV | **GPIO4** |
| SCK (clock, master) | **P1.06** | HV↔LV | **GPIO6** |
| CS (active-low) | **P1.07** | HV↔LV | **GPIO5** |
| READY (slave→master) | **P1.03** (GPIO input) | HV↔LV | **GPIO3** (output) |
| GND | P7 pin 2 | GND rail | GND |
| 3.3 V | — | 3.3 V HV rail | 3V3 |
| 1.8 V | VDD_NRF / P14 | 1.8 V LV rail | — |

> **MOSI / MISO naming:** "MOSI" is always from the master's perspective.
> On the nRF (master), **MOSI = output** (P1.04 drives data to ESP32
> GPIO7). On the ESP32 firmware, `mosi_io_num = PIN_MOSI = 7` refers to
> the **same wire** seen from the slave side. MISO is the reverse: nRF
> P1.05 is an input; ESP32 GPIO4 is an output.

### Level shifter wiring (TXS0108E example)

```
nRF DK (1.8 V side)          TXS0108E           ESP32-C3 (3.3 V side)
──────────────────────        ─────────          ────────────────────
VCCA ← 1.8 V (VDD_NRF)      VCCA    VCCB →      3.3 V
GND  ─────────────────────── GND ─────────────── GND
P1.04 (MOSI) ──────────────► A1      B1 ────────► GPIO7
P1.05 (MISO) ◄────────────── A2      B2 ◄──────── GPIO4
P1.06 (SCK)  ──────────────► A3      B3 ────────► GPIO6
P1.07 (CS)   ──────────────► A4      B4 ────────► GPIO5
P1.03 (READY)◄────────────── A5      B5 ◄──────── GPIO3
```

The TXS0108E is auto-direction (no direction control pin needed), which
works well for MOSI, SCK, CS (master-driven). For MISO and READY
(slave-driven) it also works because the ESP32 side drives the line.

### READY handshake detail

The ESP32 firmware sets `PIN_READY` (GPIO3) **HIGH** just before it
calls `spi_slave_transmit()`. The nRF polls `P1.03` and starts the
SPI transfer only after it sees HIGH. This prevents a transaction from
starting before the slave's DMA is armed.

After the transaction completes, the ESP32 sets `PIN_READY` LOW and
immediately loops back to call `spi_slave_transmit()` again. The nRF
therefore sees a brief LOW → HIGH transition between every transaction.

If `P1.03` stays LOW permanently:
- The ESP32 firmware is not running.
- GPIO3 is not wired to P1.03.
- The level shifter is not powered.

If `P1.03` stays HIGH permanently:
- P1.03 may be floating and reading noise.
- The level shifter output may be tied to 1.8 V.

### Transaction format

```
nRF TX (32 bytes):
  [0]    0xAA  — test command byte 0 (ESP32 recognises 0xAA 0x55)
  [1]    0x55  — test command byte 1
  [2-5]  nRF sequence counter (uint32, big-endian)
  [6-31] ascending pattern: buf[i] == i

ESP32 RX → prints "Received TEST command!" on its Serial monitor.

ESP32 TX (32 bytes):
  [0-3]  ESP32 transaction counter (uint32, big-endian)
  [4]    0xA5  — sensor identifier
  [5]    0x01  — status OK
  [6-31] ascending pattern: buf[i] == i
```

Both sides send simultaneously. The nRF logs the response over RTT.

### Expected RTT output (with CONFIG_APP_SPI_TOUR=y)

```
[00:00:00.xxx] <inf> spi_tour: SPI tour: bus=spi@...  mode=0  freq=1 MHz  cs=P1.07  ready=P1.03
[00:00:00.xxx] <inf> spi_tour: --- SPI Transaction 0 ---
[00:00:00.xxx] <inf> spi_tour:   ESP32 counter : 0
[00:00:00.xxx] <inf> spi_tour:   Sensor ID     : 0xA5  (expect 0xA5)
[00:00:00.xxx] <inf> spi_tour:   Status        : 0x01  (expect 0x01)
[00:00:00.xxx] <inf> spi_tour:   Response: VALID
[00:00:00.xxx] <inf> spi_tour:   Pattern [6-31]: OK
```

### Troubleshooting SPI

| Symptom | Likely cause |
|---|---|
| `SPI bus ... not ready` | `CONFIG_SPI=y` missing or overlay not applied |
| `Timeout waiting for READY` | GPIO3→P1.03 not wired; ESP32 not running; level shifter unpowered |
| `spi_transceive_dt failed` | MOSI/MISO/SCK wiring error or CS GPIO misconfigured |
| `Sensor ID: 0x00` | MISO floating (ESP32 GPIO4 → P1.05 not connected) |
| `Pattern: MISMATCH` | Noise on MISO or clock — reduce SPI frequency, shorten wires |
| ESP32 prints garbage RX | MOSI wired to wrong ESP32 pin |
| ESP32 prints "Received TEST command!" but nRF sees wrong data | MISO swapped with MOSI |

### Increasing SPI clock speed

After confirming 1 MHz works, change `spi-max-frequency` in the overlay:

```dts
esp32_slave: esp32_slave@0 {
    compatible = "vnd,spi-device";
    reg = <0>;
    spi-max-frequency = <4000000>;  /* 4 MHz */
};
```

Rebuild and flash. The ESP32 firmware handles any frequency the master
can generate because it uses hardware SPI in slave mode (the slave does
not control SCLK). Practical limit on breadboard wires with a level
shifter is typically 2–4 MHz.

---

## P2 header quick reference

The DK's P2 header exposes GPIO pins from Port 0 and Port 1. Labels are
printed on the PCB silkscreen as `P1.xx`. Use a continuity tester or the
[nRF54L15 DK user guide](https://docs.nordicsemi.com/bundle/ug_nrf54l15_dk)
to confirm the physical pin number for your board revision before wiring.

Pins used by this project (all on Port 1):

| GPIO | Function | Peripheral |
|------|----------|------------|
| P1.03 | READY input | SPI (ESP32 → nRF) |
| P1.04 | MOSI output | SPI (nRF → ESP32) |
| P1.05 | MISO input  | SPI (ESP32 → nRF) |
| P1.06 | SCK output  | SPI (nRF clock)   |
| P1.07 | CS output   | SPI (nRF → ESP32) |
| P1.12 | SDA         | I2C (nRF ↔ MAX30101) |
| P1.13 | SCL         | I2C (nRF → MAX30101) |
| P1.14 | INT input   | I2C (optional) |
