/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * ---------------------------------------------------------------------------
 * Arduino Wire  ->  Zephyr I2C
 * ---------------------------------------------------------------------------
 *
 * Arduino (ESP32):
 *
 *     Wire.beginTransmission(0x57);
 *     Wire.write(0xFF);                 // PART_ID register
 *     Wire.endTransmission(false);      // repeated start
 *     Wire.requestFrom(0x57, 1);
 *     uint8_t id = Wire.read();
 *
 * Zephyr:
 *
 *     i2c_reg_read_byte_dt(&i2c, 0xFF, &id);
 *
 * The helper expands to: START, ADDR+W, reg, RESTART, ADDR+R, data, STOP.
 * You never see the address in C because it is in the Devicetree (`reg =
 * <0x57>`). I2C_DT_SPEC_GET() builds a struct i2c_dt_spec { bus, addr }
 * from that node at compile time — the same pattern a real in-tree driver
 * uses (`config->i2c`).
 *
 * The SPI equivalent of this file would call spi_transceive_dt() and the
 * Devicetree node would have `cs-gpios` plus `spi-max-frequency` instead
 * of an I2C address. See docs/arduino-to-zephyr-i2c-spi.md.
 */

#include "i2c_tour.h"

#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(i2c_tour, LOG_LEVEL_INF);

/* Datasheet register map, MAX30101/MAX30102. MAX30100 is different. */
#define MAX3010X_REG_REV_ID  0xFE
#define MAX3010X_REG_PART_ID 0xFF

#define MAX3010X_PART_ID_30101 0x15 /* MAX30101 and MAX30102 */
#define MAX3010X_PART_ID_30100 0x11 /* MAX30100, different FIFO format */

int i2c_tour_identify(const struct device *sensor)
{
	const struct i2c_dt_spec i2c = I2C_DT_SPEC_GET(DT_ALIAS(heart_rate_sensor));
	uint8_t part_id = 0;
	uint8_t rev_id = 0;
	int err;

	ARG_UNUSED(sensor);

	if (!i2c_is_ready_dt(&i2c)) {
		LOG_ERR("I2C bus %s is not ready (Devicetree status != okay, or driver failed to init)",
			i2c.bus->name);
		return -ENODEV;
	}

	LOG_INF("I2C tour: bus=%s  7-bit address=0x%02x  (from DT, not from C)",
		i2c.bus->name, i2c.addr);

	err = i2c_reg_read_byte_dt(&i2c, MAX3010X_REG_PART_ID, &part_id);
	if (err) {
		LOG_ERR("PART_ID read failed (%d). Check SDA=P1.12, SCL=P1.13, GND, and 1.8 V VDD.",
			err);
		return -EIO;
	}

	err = i2c_reg_read_byte_dt(&i2c, MAX3010X_REG_REV_ID, &rev_id);
	if (err) {
		LOG_ERR("REV_ID read failed (%d)", err);
		return -EIO;
	}

	LOG_INF("PART_ID=0x%02x  REV_ID=0x%02x", part_id, rev_id);

	switch (part_id) {
	case MAX3010X_PART_ID_30101:
		LOG_INF("Chip is MAX30101 or MAX30102. FIFO is 18-bit RED/IR (and GREEN on 30101).");
		return 0;
	case MAX3010X_PART_ID_30100:
		LOG_ERR("Chip is MAX30100. This firmware's in-tree driver is MAX30101/102 only.");
		return -ENOTSUP;
	default:
		LOG_ERR("Unknown PART_ID 0x%02x — is this actually a MAX3010x at 0x57?", part_id);
		return -ENOTSUP;
	}
}
