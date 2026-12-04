# Wiring Guide

Covers all physical connections for this project and the **nRF54L15 → nRF54LM20 migration**.

---

## Contents

1. [Voltage warning](#voltage-warning)
2. [I2C — MAX30101/102 to DK A](#1-i2c--max30101102-to-dk-a)
3. [SPI — DK A (master) to DK B (slave)](#2-spi--dk-a-master-to-dk-b-slave)
4. [nRF54L15 DK pin mapping](#3-nrf54l15-dk-pin-mapping)
5. [Custom PCB migration checklist](#4-custom-pcb-migration-checklist)

---

## Voltage warning

Both DK variants run at **1.8 V I/O** on their expansion headers.  
No level shifter is needed between two nRF DKs — connect them directly.

> If you later add a 3.3 V peripheral (Arduino, ESP32, Raspberry Pi GPIO),
> you **must** use a bidirectional level shifter on every shared signal line.
> Exceeding 1.8 V on a GPIO input risks permanent damage to the nRF SoC.

---

## 1. I2C — MAX30101/102 to DK A

### nRF54LM20 DK

| MAX3010x pin | nRF54LM20 DK P2 | Overlay reference |
|---|---|---|
| SDA | **P1.12** | `NRF_PSEL(TWIM_SDA, 1, 12)` |
| SCL | **P1.13** | `NRF_PSEL(TWIM_SCL, 1, 13)` |
| INT | **P1.14** | Optional — only for trigger mode |
| GND | P7 pin 2 | Common ground |
| VDD (1.8 V) | VDD_NRF / P14 nRF side | The 1.8 V I/O rail on the DK |
| VLED+ / VIN | P7 pin 1 (5 V) | Only if the module needs its own LDO supply |

### nRF54L15 DK

| MAX3010x pin | nRF54L15 DK P2 | Note |
|---|---|---|
| SDA | **P1.12** | Same as nRF54LM20 |
| SCL | **P1.14** | **Changed** — P1.13 is Button0 on the L15 DK |
| INT | **P1.11**+ | Optional; choose any free pin not used by SPI |
| GND | P7 pin 2 | |
| VDD (1.8 V) | VDD_NRF / P14 | |

> P1.13 is `Button0` on the nRF54L15 DK. Using it for I2C SCL would
> break the button. Use P1.14 (or any other free pin — just update the
> overlay and rewire).

### I2C notes

- Pull-ups: the TWIM driver enables internal pull-ups. Add external 4.7 kΩ
  to 1.8 V only if you see NACK errors on wires longer than ~20 cm.
- I2C address: `0x57` (fixed on all MAX3010x variants).
- Do **not** apply 3.3 V to VDD. Use a 1.8 V module or a 1.8 V LDO.

---

## 2. SPI — DK A (master) to DK B (slave)

Wire the two DKs **directly** — same voltage rail, no level shifter needed.

### nRF54LM20 DK ↔ nRF54LM20 DK

| Signal | DK A P2 (master) | DK B P2 (slave) | Direction |
|---|---|---|---|
| MOSI | **P1.04** | **P1.04** | A → B |
| MISO | **P1.05** | **P1.05** | B → A |
| SCK  | **P1.06** | **P1.06** | A → B |
| CS   | **P1.07** | **P1.07** | A → B |
| READY| **P1.03** (input) | **P1.03** (output) | B → A |
| GND  | P7 pin 2 | P7 pin 2 | tie together |

### nRF54L15 DK ↔ nRF54L15 DK

| Signal | DK A P2 (master) | DK B P2 (slave) | Direction |
|---|---|---|---|
| MOSI | **P1.06** | **P1.06** | A → B |
| MISO | **P1.07** | **P1.07** | B → A |
| SCK  | **P1.11** | **P1.11** | A → B |
| CS   | **P1.10** | **P1.10** | A → B |
| READY| **P1.09** (input) | **P1.09** (output) | B → A |
| GND  | P7 pin 2 | P7 pin 2 | tie together |

> **READY** is the only signal whose GPIO *direction* differs between the two DKs.
> DK B drives it HIGH just before entering `spi_transceive()`.
> DK A polls it and starts the transfer only after it goes HIGH.
> The overlay points the `spi-ready` alias at the same physical pin on both boards.

> **CS** on the nRF54L15 DK is P1.10 (also LED1). LED1 will not light
> while SPI is active — the pin is claimed by the SPIM/SPIS hardware.

### READY handshake detail

```
DK B (slave)                       DK A (master)
─────────────────────────────       ─────────────────────────────
gpio_pin_set(READY, HIGH)   ──────► gpio_pin_get(READY) == 1 ?
spi_transceive()  ◄──CS assert──    spi_transceive_dt()
                  ◄─── SCK ──────
                  ◄─── MOSI ─────
                  ──── MISO ─────►
                  ───CS release──
gpio_pin_set(READY, LOW)            loop
```

If READY stays LOW permanently: DK B is not running, or the READY wire
is not connected.

If READY stays HIGH permanently: the READY pin may be floating — add a
pull-down in the overlay (`GPIO_PULL_DOWN` on DK A's input config).

### Transaction format

```
DK A TX (32 bytes):
  [0]    0xAA  — test command byte 0
  [1]    0x55  — test command byte 1
  [2-5]  DK A sequence counter (uint32, big-endian)
  [6-31] ascending pattern (buf[i] == i)

DK B TX (32 bytes, sent simultaneously):
  [0-3]  DK B transaction counter (uint32, big-endian)
  [4]    0xA5  — sensor identifier
  [5]    0x01  — status OK
  [6-31] ascending pattern (buf[i] == i)
```

---

## 3. nRF54L15 DK pin mapping

### What is the same between nRF54LM20 and nRF54L15

| Item | Same? |
|---|---|
| DT node label `spi22` | ✅ Identical — same register address `0xc8000` |
| DT node label `i2c21` | ✅ Identical — same register address `0xc7000` |
| All C source code | ✅ Zero changes needed |
| `spi_role_slave.overlay` | ✅ Works unchanged — references pinctrl symbols defined in the board overlay |
| Kconfig / `prj.conf` | ✅ Unchanged |
| Build command (`-DSPI_ROLE=master/slave`) | ✅ Unchanged |
| Board target string | ❌ `nrf54l15dk/nrf54l15/cpuapp` |
| Overlay file | ❌ `boards/nrf54l15dk_nrf54l15_cpuapp.overlay` (provided) |

### Pin-by-pin comparison

| Signal | nRF54LM20 DK | nRF54L15 DK | Why it changed |
|---|---|---|---|
| SPI MOSI | P1.04 | **P1.06** | P1.04 = UART20 TX on L15 DK |
| SPI MISO | P1.05 | **P1.07** | P1.05 = UART20 RX on L15 DK |
| SPI SCK  | P1.06 | **P1.11** | P1.06 = UART20 RTS on L15 DK |
| SPI CS   | P1.07 | **P1.10** | P1.07 = UART20 CTS on L15 DK |
| READY    | P1.03 | **P1.09** | P1.03 not on L15 DK expansion header |
| I2C SDA  | P1.12 | **P1.12** | ✅ Same |
| I2C SCL  | P1.13 | **P1.14** | P1.13 = Button0 on L15 DK |

### Why the nRF54L15 DK uses different SPI pins

The L15 DK routes its console UART (UART20) through P1.04/P1.05/P1.06/P1.07 by
default. Those are exactly the pins the nRF54LM20 overlay uses for SPI.

The `nrf54l15dk_nrf54l15_cpuapp.overlay` resolves this by stripping UART20
hardware flow control (freeing P1.06/P1.07) and using the L15 DK's
pre-defined `spi22_default` pinctrl group (P1.06/P1.07/P1.11), which the
board package already declares. Console TX/RX (P1.04/P1.05) are untouched.

### How to build for nRF54L15 DK

Same build command — just change the board:

```bash
# DK A (master) on nRF54L15
west build -b nrf54l15dk/nrf54l15/cpuapp -d build_l15_dka -- -DSPI_ROLE=master

# DK B (slave) on nRF54L15
west build -b nrf54l15dk/nrf54l15/cpuapp -d build_l15_dkb -- -DSPI_ROLE=slave
```

In nRF Connect for VS Code: add a new build configuration, select
`nrf54l15dk/nrf54l15/cpuapp` as the board, keep `-DSPI_ROLE=master/slave`.

---

## 4. Custom PCB migration checklist

If the electrical team is laying out a custom PCB with the nRF54L15:

```
[ ] Decide pin assignments for SPI (MOSI, MISO, SCK, CS) and READY
[ ] Decide pin assignments for I2C (SDA, SCL)
[ ] All chosen pins must be on the same GPIO port as the overlay's &gpio1
    (nRF54L15 gpio0 = P0.00-P0.06, gpio1 = P1.00-P1.15, gpio2 = P2.00-P2.10)
[ ] Create boards/<your_board>_cpuapp.overlay by copying the nRF54L15 DK
    overlay and updating all NRF_PSEL(...) port/pin numbers to match the schematic
[ ] Update the spi-ready alias gpios = <&gpioX Y GPIO_ACTIVE_HIGH> to
    match your READY pin
[ ] No C code changes needed — node labels spi22 / i2c21 are identical
    on the nRF54L15 chip
[ ] Board target string: use your custom board name registered in boards/
    or test on the DK first with the DK overlay
```

### Can you use the exact same pins as the nRF54LM20 overlay?

Yes — if your PCB routes MOSI/MISO/SCK/CS to P1.04/P1.05/P1.06/P1.07
and I2C to P1.12/P1.13 (the nRF54LM20 DK assignments), those pins are
all valid on the nRF54L15 chip (gpio1 has P1.00–P1.15). Just copy the
nRF54LM20 overlay and rename the file to match your board target.
No conflict arises because your PCB has no UART console competing for those pins.

---

## GPIO port quick-reference

### nRF54LM20

| Port | Zephyr node | Pins | Notes |
|------|------------|------|-------|
| P0 | `&gpio0` | P0.00–P0.09 | 10 pins |
| P1 | `&gpio1` | P1.00–P1.31 | 32 pins |
| P2 | `&gpio2` | P2.00–P2.10 | 11 pins |
| P3 | `&gpio3` | P3.00–P3.12 | 13 pins — not on P2 header |

### nRF54L15

| Port | Zephyr node | Pins | Notes |
|------|------------|------|-------|
| P0 | `&gpio0` | P0.00–P0.06 | 7 pins |
| P1 | `&gpio1` | P1.00–P1.15 | 16 pins |
| P2 | `&gpio2` | P2.00–P2.10 | 11 pins |

> The nRF54L15 has no Port 3 and gpio1 tops out at P1.15 (not P1.31).
> Overlay code using `gpio1` pins P1.00–P1.15 is compatible with both chips.
> The nRF54LM20-specific pins P1.16–P1.31 and all of P3 do not exist on the L15.
