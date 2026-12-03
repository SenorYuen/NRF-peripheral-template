/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * main.c — entry point for both DK A (master) and DK B (slave).
 *
 * The SPI role is selected at build time via Kconfig:
 *
 *   CONFIG_APP_SPI_ROLE_MASTER=y  →  DK A: I2C sensor loop + SPI master
 *   CONFIG_APP_SPI_ROLE_SLAVE=y   →  DK B: SPI slave service loop only
 *
 * Both images compile from this single file.  The #if blocks below are
 * resolved at compile time — the compiler sees only one code path, so
 * there is no runtime branch overhead.
 *
 * Arduino mental model
 * --------------------
 * setup()  ->  main() until the while(1)
 * loop()   ->  the while(1) body
 * delay()  ->  k_msleep()
 * Serial   ->  LOG_INF / printk  (SEGGER RTT, see prj.conf)
 * Wire     ->  i2c_tour.c / sensor driver (master only)
 * SPI      ->  spi_tour.c (master) or spi_slave.c (slave)
 *
 * Files to read next
 * ------------------
 *   boards/*_cpuapp.overlay        pins for both I2C and SPI
 *   boards/spi_role_slave.overlay  swaps SPIM for SPIS on DK B
 *   prj_spi_master.conf            Kconfig fragment for DK A
 *   prj_spi_slave.conf             Kconfig fragment for DK B
 *   i2c_tour.c                     raw I2C register reads (Arduino Wire map)
 *   spi_tour.c                     SPI master transactions  (DK A)
 *   spi_slave.c                    SPI slave service loop   (DK B)
 *   docs/arduino-to-zephyr-i2c-spi.md  I2C vs SPI API comparison
 *   docs/wiring-nrf54lm20dk.md         two-DK wiring table
 */

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

/* Master-only headers — not compiled into the slave image */
#if IS_ENABLED(CONFIG_APP_SPI_ROLE_MASTER)
#include "i2c_tour.h"
#include "spi_tour.h"
#include <zephyr/drivers/sensor.h>
#endif

/* Slave-only header — not compiled into the master image */
#if IS_ENABLED(CONFIG_APP_SPI_ROLE_SLAVE)
#include "spi_slave.h"
#endif

LOG_MODULE_REGISTER(app, LOG_LEVEL_INF);

/* =========================================================================
 * Status LED — shared between both roles, toggles once per loop iteration
 * ========================================================================= */
#if DT_NODE_EXISTS(DT_ALIAS(led0))
static const struct gpio_dt_spec status_led =
	GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);
#else
static const struct gpio_dt_spec status_led = {0};
#endif

static int status_led_setup(void)
{
	if (status_led.port == NULL) {
		return 0;
	}
	if (!gpio_is_ready_dt(&status_led)) {
		return -ENODEV;
	}
	return gpio_pin_configure_dt(&status_led, GPIO_OUTPUT_INACTIVE);
}

static void status_led_toggle(void)
{
	if (status_led.port != NULL) {
		gpio_pin_toggle_dt(&status_led);
	}
}

/* =========================================================================
 * main
 * ========================================================================= */
int main(void)
{
	int err;

	err = status_led_setup();
	if (err) {
		LOG_WRN("Status LED not available (%d) - continuing", err);
	}

/* -------------------------------------------------------------------------
 * DK B — SPI slave path
 *
 * The slave image is stripped down: no I2C, no sensor driver, no MAX30101.
 * It simply loops on spi_slave_service(), which blocks until DK A sends a
 * transaction, then responds and logs the received command.
 *
 * LED0 toggles on every completed transaction so you can see activity
 * without opening RTT.
 * ---------------------------------------------------------------------- */
#if IS_ENABLED(CONFIG_APP_SPI_ROLE_SLAVE)

	printk("\n*** SPI slave (DK B) on %s ***\n", CONFIG_BOARD);
	printk("Waiting for SPI master transactions from DK A.\n");
	printk("Open SEGGER RTT Viewer / `west rtt` for logs.\n");

	while (1) {
		/*
		 * spi_slave_service() arms the SPIS peripheral, drives
		 * READY HIGH, blocks until DK A sends a transaction, then
		 * returns.  The loop immediately re-arms for the next one.
		 */
		err = spi_slave_service();
		if (err) {
			LOG_ERR("SPI slave error (%d) — retrying in 100 ms", err);
			k_msleep(100);
		}
		status_led_toggle();
	}

/* -------------------------------------------------------------------------
 * DK A — SPI master + I2C sensor path
 *
 * This is the original firmware behaviour: boot, identify the MAX30101
 * over I2C, then poll RED + IR samples.  SPI master transactions are
 * interleaved once per sensor sample to exercise both buses.
 * ---------------------------------------------------------------------- */
#elif IS_ENABLED(CONFIG_APP_SPI_ROLE_MASTER)

	printk("\n*** MAX3010x I2C + SPI master (DK A) on %s ***\n", CONFIG_BOARD);
	printk("Open SEGGER RTT Viewer / `west rtt` for logs.\n");

	const struct device *sensor = DEVICE_DT_GET(DT_ALIAS(heart_rate_sensor));
	bool sensor_ok = device_is_ready(sensor);

	if (!sensor_ok) {
		/*
		 * MAX30101 not found — most likely not wired yet.
		 * DK A will still run the SPI master loop so the two-DK
		 * SPI link can be tested independently of the sensor.
		 * Wire up MAX30101 later and it will be used automatically.
		 */
		LOG_WRN("Sensor %s not ready — running SPI-only mode.", sensor->name);
		LOG_WRN("Check MAX30101 wiring / overlay if sensor data is needed.");
	} else {
		LOG_INF("Sensor ready: %s", sensor->name);
	}

#if IS_ENABLED(CONFIG_APP_I2C_TOUR)
	if (sensor_ok) {
		err = i2c_tour_identify(sensor);
		if (err) {
			LOG_WRN("I2C identify failed (%d). Sensor data disabled.", err);
			sensor_ok = false;
		}
	}
#endif

	/*
	 * Warm-up SPI transaction before the sensor loop.
	 * Errors here are non-fatal — the loop runs regardless.
	 */
	LOG_INF("SPI warm-up: first transaction with DK B slave...");
	err = spi_tour_transact();
	if (err) {
		LOG_WRN("SPI warm-up failed (%d). Will retry each loop.", err);
	}

	if (sensor_ok) {
		LOG_INF("Streaming RED + IR. Place a fingertip over the sensor.");
		LOG_INF("Values are 18-bit ADC counts. LED0 blinks once per sample.");
	} else {
		LOG_INF("SPI-only mode: sending counter frames to DK B every %d ms.",
			CONFIG_APP_SAMPLE_PERIOD_MS);
	}

	uint32_t n = 0;

	while (1) {
		if (sensor_ok) {
			struct sensor_value red;
			struct sensor_value ir;

			err = sensor_sample_fetch(sensor);
			if (err) {
				LOG_ERR("sensor_sample_fetch failed (%d)", err);
				k_msleep(CONFIG_APP_SAMPLE_PERIOD_MS);
				continue;
			}

			err = sensor_channel_get(sensor, SENSOR_CHAN_RED, &red);
			if (err) {
				LOG_ERR("RED channel_get failed (%d)", err);
				k_msleep(CONFIG_APP_SAMPLE_PERIOD_MS);
				continue;
			}

			err = sensor_channel_get(sensor, SENSOR_CHAN_IR, &ir);
			if (err) {
				LOG_ERR("IR channel_get failed (%d)", err);
				k_msleep(CONFIG_APP_SAMPLE_PERIOD_MS);
				continue;
			}

			/*
			 * sensor_value is {val1, val2} — integer + millionths.
			 * The MAX30101 driver returns the raw 18-bit ADC count in
			 * val1 and 0 in val2 (no SI conversion).
			 */
			LOG_INF("n=%u  RED=%d  IR=%d", n, red.val1, ir.val1);
		} else {
			/* No sensor — just log the loop counter so there is
			 * visible output even without the MAX30101.           */
			LOG_INF("n=%u  (no sensor — SPI-only mode)", n);
		}

		status_led_toggle();
		n++;

		/*
		 * One SPI transaction per loop iteration regardless of whether
		 * the sensor is present.  SPI and I2C are on independent buses.
		 */
		err = spi_tour_transact();
		if (err && err != -ETIMEDOUT) {
			LOG_WRN("SPI master error (%d)", err);
		}

		k_msleep(CONFIG_APP_SAMPLE_PERIOD_MS);
	}

#else
#error "No SPI role selected. Set CONFIG_APP_SPI_ROLE_MASTER=y or CONFIG_APP_SPI_ROLE_SLAVE=y."
#endif /* role select */

	return 0;
}
