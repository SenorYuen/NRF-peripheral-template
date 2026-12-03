# Arduino → Zephyr: I2C and SPI Driver Programming

A side-by-side comparison for developers coming from the Arduino / ESP32 world.

---

## The core idea: Devicetree removes bus details from C

In Arduino, bus configuration is baked into C/C++:

```cpp
// Arduino — everything hardcoded in C
Wire.begin(21, 22);           // SDA pin, SCL pin
SPI.begin(18, 19, 23, 5);    // SCK, MISO, MOSI, CS
```

In Zephyr, those details live in the **Devicetree overlay** (`boards/*.overlay`), not in C. The C code only names a *node*; the build system fills in the rest:

```c
// Zephyr — bus, pins, address/CS are all from DT
const struct i2c_dt_spec  i2c_dev = I2C_DT_SPEC_GET(DT_ALIAS(heart_rate_sensor));
const struct spi_dt_spec  spi_dev = SPI_DT_SPEC_GET(DT_NODELABEL(esp32_slave), ...);
```

Change a pin? Edit the overlay. Rebuild. No C file changes.

---

## I2C

### Arduino (ESP32)

```cpp
Wire.beginTransmission(0x57);  // 7-bit address
Wire.write(0xFF);              // register to read
Wire.endTransmission(false);   // repeated-start (keep bus)
Wire.requestFrom(0x57, 1);
uint8_t id = Wire.read();
```

### Zephyr equivalent

```c
#include <zephyr/drivers/i2c.h>

// i2c_dt_spec is {bus_device_ptr, 7-bit address}.
// Address comes from reg = <0x57> in the DT node — never from C.
const struct i2c_dt_spec i2c = I2C_DT_SPEC_GET(DT_ALIAS(heart_rate_sensor));

uint8_t id;
i2c_reg_read_byte_dt(&i2c, 0xFF, &id);
// Expands to: START, ADDR+W, 0xFF, RESTART, ADDR+R, id, STOP
```

### Key I2C API calls

| Arduino                              | Zephyr                                     |
|--------------------------------------|--------------------------------------------|
| `Wire.begin(sda, scl)`               | Devicetree `pinctrl` + `&i2c21 { ... }`    |
| `Wire.beginTransmission(addr)`       | (implicit in helpers)                      |
| `Wire.write(reg)`                    | (implicit in helpers)                      |
| `Wire.endTransmission(false)`        | (implicit in helpers)                      |
| `Wire.requestFrom(addr, len)`        | (implicit in helpers)                      |
| `Wire.read()`                        | (implicit in helpers)                      |
| Read 1 register byte                 | `i2c_reg_read_byte_dt(&spec, reg, &val)`   |
| Write 1 register byte                | `i2c_reg_write_byte_dt(&spec, reg, val)`   |
| Burst read (multiple bytes)          | `i2c_burst_read_dt(&spec, reg, buf, len)`  |
| Raw multi-message transaction        | `i2c_transfer_dt(&spec, msgs, num_msgs)`   |

### I2C Devicetree node (excerpt from the board overlay)

```dts
&i2c21 {
    status = "okay";
    pinctrl-0 = <&i2c21_default>;   /* SDA=P1.12, SCL=P1.13 */
    pinctrl-names = "default", "sleep";

    max30101: max30101@57 {
        compatible = "maxim,max30101";
        reg = <0x57>;               /* the 7-bit I2C address */
        status = "okay";
        /* sensor-specific properties ... */
    };
};
```

The in-tree `maxim,max30101` driver uses `i2c_reg_read_byte_dt()` and
`i2c_burst_read_dt()` internally. Your app only calls
`sensor_sample_fetch()` / `sensor_channel_get()` and never touches the
I2C bus directly — unless you are writing `i2c_tour.c`-style debug code.

---

## SPI

### Arduino (ESP32 slave — from the companion firmware)

```cpp
// ESP32 firmware configures itself as slave:
spi_bus_config_t busConfig = { .mosi_io_num = 7, .miso_io_num = 4, .sclk_io_num = 6 };
spi_slave_interface_config_t slaveConfig = { .spics_io_num = 5, .mode = 0 };
spi_slave_initialize(SPI2_HOST, &busConfig, &slaveConfig, SPI_DMA_DISABLED);
```

### Zephyr SPI master equivalent (nRF54LM20)

```c
#include <zephyr/drivers/spi.h>

// spi_dt_spec holds: { bus_ptr, { frequency, op_flags, slave_index, cs_gpio } }
// All populated at compile time from the Devicetree node.
static const struct spi_dt_spec esp32 = SPI_DT_SPEC_GET(
    DT_NODELABEL(esp32_slave),
    SPI_WORD_SET(8) | SPI_TRANSFER_MSB | SPI_OP_MODE_MASTER,
    0  /* extra CS delay (ns) */
);

uint8_t tx[32] = { 0xAA, 0x55, ... };
uint8_t rx[32];

struct spi_buf        tx_bufs[] = {{ .buf = tx, .len = 32 }};
struct spi_buf        rx_bufs[] = {{ .buf = rx, .len = 32 }};
const struct spi_buf_set tx_set = { .buffers = tx_bufs, .count = 1 };
const struct spi_buf_set rx_set = { .buffers = rx_bufs, .count = 1 };

// One call: asserts CS, clocks 32 bytes full-duplex, releases CS.
spi_transceive_dt(&esp32, &tx_set, &rx_set);
```

### Key SPI API calls

| Arduino (master)                    | Zephyr                                            |
|-------------------------------------|---------------------------------------------------|
| `SPI.begin(sck, miso, mosi, cs)`    | Devicetree `pinctrl` + `cs-gpios` on `&spi22`    |
| `SPI.beginTransaction(settings)`    | Embedded in `spi_dt_spec.config`                  |
| `digitalWrite(CS, LOW)`             | Automatic inside `spi_transceive_dt()`            |
| `SPI.transfer(buf, len)`            | `spi_transceive_dt(&spec, &tx_set, &rx_set)`      |
| `SPI.transfer(buf, len)` TX only    | `spi_write_dt(&spec, &tx_set)`                    |
| `SPI.transfer(buf, len)` RX only    | `spi_read_dt(&spec, &rx_set)`                     |
| `digitalWrite(CS, HIGH)`            | Automatic inside `spi_transceive_dt()`            |
| `SPI.endTransaction()`              | Implicit                                          |

### SPI Devicetree node (excerpt from the board overlay)

```dts
&spi22 {
    status = "okay";
    pinctrl-0 = <&spi22_default>;   /* MOSI=P1.04, MISO=P1.05, SCK=P1.06 */
    pinctrl-names = "default", "sleep";
    cs-gpios = <&gpio1 7 GPIO_ACTIVE_LOW>;  /* CS = P1.07, active-low */

    esp32_slave: esp32_slave@0 {
        compatible = "vnd,spi-device";
        reg = <0>;                  /* index into cs-gpios */
        spi-max-frequency = <1000000>;  /* 1 MHz */
    };
};
```

Notice what **changed** vs I2C:
- `cs-gpios` replaces `reg = <addr>` for device selection.
- No address byte on the bus — CS is the selector.
- `spi-max-frequency` replaces the implicit I2C 100 kHz default.
- `SPI_DT_SPEC_GET` replaces `I2C_DT_SPEC_GET`.
- `spi_transceive_dt` replaces `i2c_reg_read_byte_dt`.

---

## The `spi_buf_set` scatter-gather design

Zephyr's SPI API accepts a *list* of buffers, not a single flat array.
This matches how DMA hardware works: you can chain a header buffer and a
payload buffer in one transaction without copying them together first.

```c
// Three-part TX: command byte, 2-byte register address, N-byte payload
struct spi_buf tx_bufs[] = {
    { .buf = cmd,     .len = 1 },
    { .buf = reg_addr,.len = 2 },
    { .buf = payload, .len = payload_len },
};
struct spi_buf_set tx = { .buffers = tx_bufs, .count = 3 };
spi_write_dt(&dev, &tx);
```

The I2C equivalent is `i2c_transfer_dt()` with an array of `i2c_msg`
structs — the same scatter-gather concept, different structure names.

---

## Full-duplex vs half-duplex

| Bus  | Direction per byte | Typical use |
|------|--------------------|-------------|
| I2C  | Half-duplex: host reads OR writes each transaction | Low-speed sensors, EEPROMs |
| SPI  | Full-duplex: master clocks out TX while simultaneously clocking in RX | High-speed sensors, flash, displays |

In this project:
- The nRF sends a 32-byte command on MOSI **at the same time** as the
  ESP32 returns a 32-byte response on MISO.
- Neither side waits for the other to "finish sending" — both shift out
  simultaneously on each clock edge.

---

## The READY handshake (this project only)

The ESP32 slave firmware uses a dedicated `GPIO3 → P1.03` line to signal
"I am ready to receive". This is not a standard SPI feature; it is a
custom protocol-level signal needed because the ESP32's
`spi_slave_transmit()` takes a small amount of time to arm its DMA after
the previous transaction.

```
ESP32 GPIO3 (output)  ──────────┐ HIGH = ready
nRF P1.03 (input)   ◄──────────┘

nRF flow:
  1. Poll P1.03 until HIGH
  2. Call spi_transceive_dt()   ← CS goes low, bytes clock
  3. ESP32 sets GPIO3 LOW after transaction completes
  4. nRF reads rx_buf, processes response
  5. Go to 1
```

A production design would typically use an interrupt-driven approach
(`gpio_add_callback()`) instead of the 1 ms polling loop in
`spi_tour.c`, especially at higher sample rates.

---

## Which bus should you use?

| Factor | I2C | SPI |
|--------|-----|-----|
| Wire count | 2 (SDA + SCL) | 4 (MOSI + MISO + SCK + CS), +1 for READY |
| Speed | Up to ~1 MHz (Fast+ mode) | Up to 32 MHz on SPIM00 |
| Multiple devices | Multi-drop (up to ~127 addresses) | One CS GPIO per device |
| Full-duplex | No | Yes |
| Complexity | Lower (helpers for single-byte ops) | Higher (scatter-gather buffers) |
| MAX30101 | Yes (default, in-tree driver) | Yes (requires custom driver) |
| ESP32 simulator | Via custom firmware | Via companion Arduino firmware |

The in-tree `maxim,max30101` Zephyr driver uses I2C. This project layers
a raw SPI bus demo on top using an ESP32-C3 acting as a generic slave,
so you can compare both APIs side-by-side on the same hardware.
