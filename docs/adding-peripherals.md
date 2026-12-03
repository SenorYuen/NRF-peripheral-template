# Adding new peripherals to this project

A practical guide for people new to nRF / Zephyr.  
Covers **GPIO input**, **I2C device**, and **SPI device** — in order of complexity.

---

## The mental model (read this first)

On Arduino, hardware config lives in C/C++ (`pinMode`, `Wire.begin(0x57)`,
`SPI.begin()`). In Zephyr it is split across **three layers**:

| Layer | File(s) | What it does | Arduino equivalent |
|---|---|---|---|
| **Devicetree** | `boards/*.overlay` | Describes the hardware wiring — which peripheral, which pins, what address | `#define MY_PIN 3`, `Wire.begin(0x57)` |
| **Kconfig** | `prj.conf`, `Kconfig` | Enables drivers and features at compile time | `#include <Wire.h>` (but resolved at build time, not runtime) |
| **C code** | `*.c` | Uses the standard Zephyr API to talk to the device | `digitalRead()`, `Wire.read()`, `SPI.transfer()` |

**Key rule:** changing a pin number means editing the overlay and rewiring —
no C file changes. Changing which driver is compiled means editing `prj.conf` —
no pin or C changes. This separation is the whole point of Devicetree.

---

## Available pins on the nRF54LM20 DK P2 header

> **All P2 header pins are 1.8 V I/O.** Do not apply 3.3 V signals directly.

The pins already used by this project:

| Pin | Function | Used by |
|-----|----------|---------|
| P1.03 | READY handshake | SPI master/slave |
| P1.04 | SPI MOSI | SPI master/slave |
| P1.05 | SPI MISO | SPI master/slave |
| P1.06 | SPI SCK  | SPI master/slave |
| P1.07 | SPI CS   | SPI master/slave |
| P1.12 | I2C SDA  | MAX30101 |
| P1.13 | I2C SCL  | MAX30101 |

**Free pins for experimentation** (not currently assigned in any overlay):

`P0.00–P0.11`, `P1.00–P1.02`, `P1.08–P1.11`, `P1.14–P1.15`

---

## 1 — GPIO input

The simplest peripheral: a button, switch, or logic-level signal.

### Step 1 — Overlay

Add a node to `boards/nrf54lm20dk_nrf54lm20b_cpuapp.overlay` (and the `_a_`
variant if you use it). GPIO inputs do **not** need a pinctrl entry — only
multi-pin peripherals like I2C/SPI do.

```dts
/ {
    buttons {
        compatible = "gpio-keys";

        my_button: my_button {
            gpios = <&gpio1 8 (GPIO_ACTIVE_LOW | GPIO_PULL_UP)>;
            label  = "My test button";
        };
    };

    aliases {
        my-button = &my_button;   /* optional: lets C code use DT_ALIAS */
    };
};
```

> **`GPIO_ACTIVE_LOW`** means the pin reads "logically 1" when it is pulled
> LOW (typical for buttons wired to GND). Flip to `GPIO_ACTIVE_HIGH` for
> pull-low / signal-high inputs.

### Step 2 — Kconfig

`CONFIG_GPIO=y` is already in `prj.conf` — nothing extra needed for a
plain input.

### Step 3 — C code

```c
#include <zephyr/drivers/gpio.h>

/* Grab the spec from the alias defined in the overlay */
static const struct gpio_dt_spec btn =
    GPIO_DT_SPEC_GET(DT_ALIAS(my_button), gpios);

int my_button_init(void)
{
    if (!gpio_is_ready_dt(&btn)) {
        return -ENODEV;
    }
    return gpio_pin_configure_dt(&btn, GPIO_INPUT);
}

int my_button_read(void)
{
    return gpio_pin_get_dt(&btn);   /* 1 = active (pressed), 0 = inactive */
}
```

#### Optional: interrupt instead of polling

```c
static struct gpio_callback btn_cb_data;

static void button_pressed(const struct device *dev,
                           struct gpio_callback *cb, uint32_t pins)
{
    LOG_INF("Button pressed!");
}

int my_button_init_irq(void)
{
    gpio_pin_configure_dt(&btn, GPIO_INPUT);
    gpio_pin_interrupt_configure_dt(&btn, GPIO_INT_EDGE_TO_ACTIVE);
    gpio_init_callback(&btn_cb_data, button_pressed, BIT(btn.pin));
    gpio_add_callback(btn.port, &btn_cb_data);
    return 0;
}
```

> **Arduino comparison:**  
> `digitalRead(pin)` → `gpio_pin_get_dt(&spec)`  
> `attachInterrupt(pin, isr, FALLING)` → `gpio_pin_interrupt_configure_dt` + `gpio_add_callback`

---

## 2 — I2C device

Adding a second I2C sensor alongside the existing MAX30101.

### Step 1 — Find the binding

Zephyr has in-tree bindings for many sensors. Check first:

```bash
ls $ZEPHYR_BASE/dts/bindings/sensor/ | grep -i <chip_name>
```

If there is a matching `.yaml` file there is a driver. If not, you will need
to write your own or use the raw I2C API (like `i2c_tour.c` does for
registers).

### Step 2 — Overlay

Append a child node under `&i2c21` (the bus already in use):

```dts
&i2c21 {
    /* existing MAX30101 node stays here */

    my_sensor: bme280@76 {
        compatible = "bosch,bme280";
        reg = <0x76>;         /* 7-bit I2C address — from the datasheet */
        status = "okay";
    };
};
```

If the chip has a configurable address pin (ADDR or SDO) check the datasheet.
`0x76` = SDO pulled LOW for BME280, `0x77` = SDO pulled HIGH.

Add an alias so C code can use a friendly name:

```dts
/ {
    aliases {
        pressure-sensor = &my_sensor;
    };
};
```

### Step 3 — Kconfig

```
# prj.conf  (or prj_spi_master.conf for DK A only)
CONFIG_I2C=y          # already on
CONFIG_SENSOR=y       # already on
CONFIG_BME280=y       # the in-tree driver symbol — check Kconfig for the exact name
```

To find the Kconfig symbol for any driver:

```bash
grep -r "config.*BME280\|config.*bme280" $ZEPHYR_BASE/drivers/sensor/
```

### Step 4 — C code

```c
#include <zephyr/drivers/sensor.h>

static const struct device *pressure =
    DEVICE_DT_GET(DT_ALIAS(pressure_sensor));

int read_pressure(void)
{
    struct sensor_value val;

    if (!device_is_ready(pressure)) {
        LOG_ERR("Pressure sensor not ready");
        return -ENODEV;
    }

    sensor_sample_fetch(pressure);
    sensor_channel_get(pressure, SENSOR_CHAN_PRESS, &val);

    /* sensor_value is {integer_part, millionths_part}             */
    /* e.g. 1013.25 hPa → val.val1 = 1013, val.val2 = 250000      */
    LOG_INF("Pressure: %d.%06d hPa", val.val1, val.val2);
    return 0;
}
```

> **Arduino comparison:**  
> `Wire.beginTransmission(0x76)` → handled by the driver internally  
> `bme.readPressure()` → `sensor_channel_get(dev, SENSOR_CHAN_PRESS, &val)`

#### No in-tree driver? Use the raw I2C API

Look at `i2c_tour.c` — it shows the raw pattern:

```c
#include <zephyr/drivers/i2c.h>

/* Get the bus from the node, not the device itself */
static const struct i2c_dt_spec my_chip =
    I2C_DT_SPEC_GET(DT_NODELABEL(my_sensor));

/* Read one register */
uint8_t val;
i2c_reg_read_byte_dt(&my_chip, REG_ADDR, &val);

/* Write one register */
i2c_reg_write_byte_dt(&my_chip, REG_ADDR, value);
```

The overlay node still needs to exist (with any `compatible` string) so
`DT_NODELABEL` resolves at compile time. Use `compatible = "vnd,i2c-device"`
if no binding exists.

---

## 3 — SPI device (second device on the master bus)

Adding a second chip to DK A's SPI bus alongside the existing slave (DK B).

### Step 1 — Overlay

Each SPI device gets its own child node under `&spi22` with a unique `reg`
(the CS index) and its own CS GPIO in the parent's `cs-gpios` list.

```dts
&spi22 {
    /* cs-gpios: index 0 = DK B slave, index 1 = new chip */
    cs-gpios = <&gpio1 7 GPIO_ACTIVE_LOW>,   /* reg=0 : DK B (existing) */
               <&gpio1 8 GPIO_ACTIVE_LOW>;   /* reg=1 : new chip        */

    /* existing DK B slave node stays */
    esp32_slave: esp32_slave@0 {
        compatible = "vnd,spi-device";
        reg = <0>;
        spi-max-frequency = <1000000>;
    };

    /* new device */
    my_spi_chip: my_chip@1 {
        compatible = "vnd,spi-device";   /* replace with real binding */
        reg = <1>;                        /* must match cs-gpios index */
        spi-max-frequency = <4000000>;    /* check your chip's datasheet */
    };
};
```

> **`reg`** in an SPI child node is the CS index into `cs-gpios`, not an
> address. It is NOT the same as the I2C address.

Add an alias:

```dts
/ {
    aliases {
        my-spi-chip = &my_spi_chip;
    };
};
```

### Step 2 — Kconfig

```
# prj.conf
CONFIG_SPI=y    # already on
```

If the chip has an in-tree driver, enable it the same way as I2C (find its
`config` symbol and add `CONFIG_<SYMBOL>=y`).

### Step 3 — C code (raw SPI, no in-tree driver)

```c
#include <zephyr/drivers/spi.h>

/* SPI_DT_SPEC_GET(node, operation, delay)
 *   operation = SPI_OP_MODE_MASTER | SPI_WORD_SET(8) | SPI_TRANSFER_MSB
 *   delay     = 0  (cs assert/deassert delay in µs, usually 0)          */
static const struct spi_dt_spec my_chip =
    SPI_DT_SPEC_GET(DT_ALIAS(my_spi_chip),
                    SPI_OP_MODE_MASTER | SPI_WORD_SET(8) | SPI_TRANSFER_MSB,
                    0);

int spi_chip_transact(uint8_t *tx_buf, uint8_t *rx_buf, size_t len)
{
    struct spi_buf tx = { .buf = tx_buf, .len = len };
    struct spi_buf rx = { .buf = rx_buf, .len = len };
    struct spi_buf_set tx_set = { .buffers = &tx, .count = 1 };
    struct spi_buf_set rx_set = { .buffers = &rx, .count = 1 };

    return spi_transceive_dt(&my_chip, &tx_set, &rx_set);
    /* CS is asserted/deasserted automatically by the driver */
}
```

> **Arduino comparison:**  
> `SPI.beginTransaction(settings)` → handled by `spi_dt_spec` at build time  
> `digitalWrite(CS, LOW)` → automatic via `cs-gpios` in the overlay  
> `SPI.transfer(byte)` → `spi_transceive_dt()`  
> `digitalWrite(CS, HIGH)` → automatic when `spi_transceive_dt()` returns

Look at `spi_tour.c` for a full working example including TX/RX buffer
alignment requirements and error handling.

---

## Checklist for adding any peripheral

```
[ ] 1. Find a free pin (see the table at the top of this doc)
[ ] 2. Add pinctrl entry to &pinctrl in the overlay (I2C/SPI only)
[ ] 3. Enable the bus node (&i2c21, &spi22) and add a child device node
[ ] 4. Add an alias under / { aliases { ... }; } for clean C access
[ ] 5. Enable CONFIG_<DRIVER>=y in prj.conf (or the role-specific fragment)
[ ] 6. In C: get the spec with *_DT_SPEC_GET or DEVICE_DT_GET
[ ] 7. Check device_is_ready() before first use
[ ] 8. Pristine build after overlay or Kconfig changes; regular build for C-only changes
```

---

## Common mistakes

| Mistake | Symptom | Fix |
|---|---|---|
| Forgetting `status = "okay"` on the bus node | `device_is_ready()` returns false silently | Add `status = "okay"` to `&i2c21` or `&spi22` in the overlay |
| Wrong I2C address in `reg` | `i2c_reg_read_byte_dt` returns `-EIO` (NACK) | Check the datasheet address table and any ADDR pin wiring |
| Missing `cs-gpios` entry for a new SPI child | Build error: CS GPIO index out of range | Add a `<&gpioX Y GPIO_ACTIVE_LOW>` entry to match the new `reg` value |
| Using 3.3 V logic on P2 header | Random glitches or no response | P2 is 1.8 V — use a level shifter or a 1.8 V module |
| Rebuilding with regular build after overlay change | Old devicetree still used | Do a **Pristine Build** after any `.overlay` or `.conf` change |
| Calling `spi_transceive_dt` with stack-allocated buffers | Hardfault or garbage data on some builds | Declare TX/RX buffers as `static` or global — EasyDMA requires them in RAM, not on the stack |

---

## Going further

- **More SPI/I2C Zephyr samples:** `$ZEPHYR_BASE/samples/sensor/` and `samples/drivers/`  
- **Full Devicetree reference:** [docs.zephyrproject.org/latest/build/dts/](https://docs.zephyrproject.org/latest/build/dts/)  
- **nRF54LM20 peripheral map:** `$ZEPHYR_BASE/dts/vendor/nordic/nrf54lm20_a_b.dtsi`  
- **All available pinctrl names:** `NRF_PSEL(...)` macros in `$ZEPHYR_BASE/include/zephyr/dt-bindings/pinctrl/nrf-pinctrl.h`  
- **Trigger-driven sensors** (interrupt pin → callback instead of polling): `gpio_pin_interrupt_configure_dt` + Zephyr sensor trigger API  
- **DMA-friendly buffers:** Zephyr's `__aligned(4)` or `static` keyword ensures EasyDMA-compatible placement
