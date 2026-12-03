/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * ---------------------------------------------------------------------------
 * ESP32 Arduino SPI slave  ->  Zephyr SPI slave
 * ---------------------------------------------------------------------------
 *
 * ESP32 (Arduino slave — the original firmware, for comparison):
 *
 *     spi_slave_initialize(SPI2_HOST, &busConfig, &slaveConfig, DMA_DISABLED);
 *     // ... in loop():
 *     digitalWrite(PIN_READY, HIGH);           // signal master we are ready
 *     spi_slave_transmit(SPI2_HOST, &t, MAX);  // blocks until master clocks
 *     digitalWrite(PIN_READY, LOW);
 *
 * Zephyr (this file — nRF54LM20 DK B):
 *
 *     // Peripheral is configured via Devicetree (spis22 node).
 *     // No "initialize" call — Zephyr's driver init handles it.
 *     gpio_pin_set_dt(&ready_pin, 1);          // drive READY HIGH
 *     spi_transceive_dt(&slave_dev, &tx, &rx); // blocks until master clocks
 *     gpio_pin_set_dt(&ready_pin, 0);          // drive READY LOW
 *
 * The response frame is byte-identical to the ESP32's prepareSPIResponse()
 * so DK A (the master) can be verified against either slave without any
 * code changes on the master side.
 *
 * See docs/arduino-to-zephyr-i2c-spi.md for the full API comparison.
 * See docs/wiring-nrf54lm20dk.md for the two-DK wiring table.
 * ---------------------------------------------------------------------------
 */

#include "spi_slave.h"

#include <string.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(spi_slave, LOG_LEVEL_INF);

/* =========================================================================
 * Devicetree: the SPIS22 peripheral (slave mode)
 *
 * Unlike the master (SPI_DT_SPEC_GET), for a slave we address the bus
 * device directly — there is no "child device" concept on a slave.
 * The slave IS the endpoint; the master selects it via CS.
 *
 * We build the spi_config manually with SPI_OP_MODE_SLAVE.  Setting
 * frequency = 0 tells the driver "I don't generate the clock; accept
 * whatever the master sends."
 *
 * Verify spis22 exists in your SDK:
 *   grep -r "spis22" $ZEPHYR_BASE/dts/arm/nordic/
 * If absent, check the nRF54LM20 SoC DTSI and update DT_NODELABEL below.
 * ========================================================================= */
/* The nRF54LM20 has no separate spis22 node — the same spi22 peripheral
 * supports both master and slave mode via its `compatible` string.
 * The spi_role_slave.overlay switches it to "nordic,nrf-spis".          */
static const struct device *spis_dev =
	DEVICE_DT_GET(DT_NODELABEL(spi22));

/*
 * SPI slave configuration.
 *
 * SPI_OP_MODE_SLAVE : this peripheral receives, not drives, the clock.
 * SPI_WORD_SET(8)   : 8-bit words — matches DK A and the ESP32 firmware.
 * SPI_TRANSFER_MSB  : MSB first — matches both sides.
 * frequency = 0     : slave; master sets the actual clock speed.
 * slave = 0         : first (only) CS — standard for a single-slave bus.
 *
 * No .cs field: SPIS manages chip-select entirely in hardware via the
 * SPIS_CSN pin defined in pinctrl (spis22_default).  Unlike SPIM, the
 * slave driver does not use the cs-gpios DT property.
 */
static const struct spi_config slave_cfg = {
	.operation = SPI_OP_MODE_SLAVE |
		     SPI_WORD_SET(8)   |
		     SPI_TRANSFER_MSB,
	.frequency = 0,
	.slave     = 0,
};

/* =========================================================================
 * READY pin: DK B P1.03 — output HIGH to signal DK A that SPIS is armed.
 *
 * DK A configures P1.03 as an INPUT and polls it.
 * DK B configures P1.03 as an OUTPUT and drives it.
 * Same physical wire, opposite directions — no overlay change needed.
 *
 * This mirrors exactly what the ESP32 firmware did with:
 *   pinMode(PIN_READY, OUTPUT);
 *   digitalWrite(PIN_READY, HIGH);  // just before spi_slave_transmit()
 * ========================================================================= */
static const struct gpio_dt_spec ready_pin = {
	.port     = DEVICE_DT_GET(DT_NODELABEL(gpio1)),
	.pin      = 3,         /* P1.03 on the DK P2 header */
	.dt_flags = GPIO_ACTIVE_HIGH,
};

/* =========================================================================
 * Buffers — 4-byte aligned for SPIS DMA (same constraint as SPIM / ESP32)
 * ========================================================================= */
#define SPI_BUFFER_SIZE 32

static __aligned(4) uint8_t tx_buf[SPI_BUFFER_SIZE];
static __aligned(4) uint8_t rx_buf[SPI_BUFFER_SIZE];

static uint32_t transaction_counter;
static bool     initialized;

/* =========================================================================
 * spi_slave_init — one-time setup on the first spi_slave_service() call
 * ========================================================================= */
static int spi_slave_init(void)
{
	if (!device_is_ready(spis_dev)) {
		LOG_ERR("SPIS device %s not ready.", spis_dev->name);
		LOG_ERR("Check: CONFIG_SPI_SLAVE=y, spi22 compatible=nordic,nrf-spis");
		LOG_ERR("in spi_role_slave.overlay, and -DSPI_ROLE=slave was passed.");
		return -ENODEV;
	}

	if (!gpio_is_ready_dt(&ready_pin)) {
		LOG_ERR("READY GPIO port %s not ready", ready_pin.port->name);
		return -ENODEV;
	}

	/*
	 * Configure P1.03 as a push-pull OUTPUT, initially LOW.
	 * This is the opposite of the master (DK A), which sets it as INPUT.
	 * The same physical wire is shared; only one end drives at a time.
	 */
	int err = gpio_pin_configure_dt(&ready_pin, GPIO_OUTPUT_INACTIVE);

	if (err) {
		LOG_ERR("READY GPIO configure failed (%d)", err);
		return err;
	}

	LOG_INF("SPI slave init: dev=%s (nordic,nrf-spis)  ready_out=P1.0%d",
		spis_dev->name, ready_pin.pin);
	LOG_INF("Waiting for DK A master transactions...");

	return 0;
}

/* =========================================================================
 * prepare_response — build the 32-byte TX frame
 *
 * Byte-identical to the ESP32 firmware's prepareSPIResponse() so the
 * master (DK A / spi_tour.c) can validate either slave without changes.
 * ========================================================================= */
static void prepare_response(void)
{
	memset(tx_buf, 0, SPI_BUFFER_SIZE);

	/* Bytes 0-3: transaction counter, big-endian */
	tx_buf[0] = (transaction_counter >> 24) & 0xFF;
	tx_buf[1] = (transaction_counter >> 16) & 0xFF;
	tx_buf[2] = (transaction_counter >>  8) & 0xFF;
	tx_buf[3] =  transaction_counter        & 0xFF;

	/* Byte 4: sensor identifier (0xA5 — same as ESP32 firmware) */
	tx_buf[4] = 0xA5;

	/* Byte 5: status OK */
	tx_buf[5] = 0x01;

	/* Bytes 6-31: ascending pattern */
	for (int i = 6; i < SPI_BUFFER_SIZE; i++) {
		tx_buf[i] = (uint8_t)i;
	}
}

/* =========================================================================
 * process_received — decode and log the master's command frame
 * ========================================================================= */
static void process_received(void)
{
	LOG_INF("--- Slave Transaction %u ---", transaction_counter);

	/* Recognise the TEST command DK A sends (0xAA 0x55) */
	if (rx_buf[0] == 0xAA && rx_buf[1] == 0x55) {
		LOG_INF("  Received TEST command from master!");
	} else {
		LOG_WRN("  Unexpected command bytes: 0x%02X 0x%02X",
			rx_buf[0], rx_buf[1]);
	}

	/* Decode master's sequence counter (bytes 2-5) */
	uint32_t master_seq =
		((uint32_t)rx_buf[2] << 24) |
		((uint32_t)rx_buf[3] << 16) |
		((uint32_t)rx_buf[4] <<  8) |
		 (uint32_t)rx_buf[5];

	LOG_INF("  Master seq : %u", master_seq);
	LOG_INF("  Slave  seq : %u", transaction_counter);
	LOG_INF("----------------------------");
}

/* =========================================================================
 * spi_slave_service — public API, called in a tight loop from main()
 * ========================================================================= */
int spi_slave_service(void)
{
	int err;

	if (!initialized) {
		err = spi_slave_init();
		if (err) {
			return err;
		}
		initialized = true;
	}

	/* Prepare the outgoing response before arming the peripheral */
	memset(rx_buf, 0, SPI_BUFFER_SIZE);
	prepare_response();

	struct spi_buf        tx_bufs[] = {{ .buf = tx_buf, .len = SPI_BUFFER_SIZE }};
	struct spi_buf        rx_bufs[] = {{ .buf = rx_buf, .len = SPI_BUFFER_SIZE }};
	const struct spi_buf_set tx = { .buffers = tx_bufs, .count = 1 };
	const struct spi_buf_set rx = { .buffers = rx_bufs, .count = 1 };

	/*
	 * Drive READY HIGH to signal DK A that the SPIS is armed.
	 *
	 * This must happen BEFORE spi_transceive_dt() so DK A's
	 * wait_for_ready() poll sees the signal and starts the transfer.
	 * The timing mirrors exactly what the ESP32 firmware did:
	 *   digitalWrite(PIN_READY, HIGH);
	 *   spi_slave_transmit(...);
	 */
	gpio_pin_set_dt(&ready_pin, 1);

	/*
	 * spi_transceive_dt() with SPI_OP_MODE_SLAVE blocks here until
	 * DK A asserts CS and clocks the full 32-byte transaction.
	 *
	 * During this time, tx_buf is shifted out on MISO while rx_buf
	 * is filled from MOSI — full-duplex, one clock per bit.
	 *
	 * Zephyr equivalent of:
	 *   spi_slave_transmit(SPI2_HOST, &transaction, portMAX_DELAY);
	 */
	err = spi_transceive(spis_dev, &slave_cfg, &tx, &rx);

	/* Transaction complete — de-assert READY */
	gpio_pin_set_dt(&ready_pin, 0);

	if (err) {
		LOG_ERR("spi_transceive (slave) failed (%d). "
			"Check MOSI/MISO/SCK/CSN wiring.", err);
		return -EIO;
	}

	process_received();
	transaction_counter++;

	return 0;
}
