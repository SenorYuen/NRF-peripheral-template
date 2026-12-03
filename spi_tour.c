/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * ---------------------------------------------------------------------------
 * Arduino SPI  ->  Zephyr SPI
 * ---------------------------------------------------------------------------
 *
 * Arduino (ESP32 master, for comparison):
 *
 *     SPI.begin(SCLK, MISO, MOSI, CS);
 *     SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
 *     digitalWrite(CS, LOW);
 *     SPI.transfer(txBuf, rxBuf, length);
 *     digitalWrite(CS, HIGH);
 *     SPI.endTransaction();
 *
 * Zephyr:
 *
 *     // All bus / CS / speed / mode details live in Devicetree.
 *     // C code is bus-agnostic — only the DT node changes for a
 *     // different device or frequency.
 *
 *     const struct spi_buf_set tx = { .buffers = tx_bufs, .count = 1 };
 *     const struct spi_buf_set rx = { .buffers = rx_bufs, .count = 1 };
 *     spi_transceive_dt(&esp32, &tx, &rx);
 *
 * spi_transceive_dt() asserts CS, clocks all bytes full-duplex, then
 * de-asserts CS — the same three operations you wrote by hand in Arduino.
 *
 * The spi_dt_spec struct is populated at compile time by SPI_DT_SPEC_GET()
 * from the Devicetree node `esp32_slave` defined in the board overlay.
 * It contains:
 *   .bus       → pointer to the SPIM controller device (spi22)
 *   .config    → { frequency, operation flags, slave index, cs_gpio }
 *
 * See docs/arduino-to-zephyr-i2c-spi.md for a side-by-side comparison of
 * the I2C and SPI driver programming models.
 * See docs/wiring-nrf54lm20dk.md for the physical wiring table.
 */

#include "spi_tour.h"

#include <string.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(spi_tour, LOG_LEVEL_INF);

/* =========================================================================
 * Devicetree: the ESP32-C3 SPI slave node
 *
 * SPI_DT_SPEC_GET() reads the DT node and builds an spi_dt_spec that
 * holds both the SPIM controller (spi22) AND the CS GPIO so that
 * spi_transceive_dt() can manage chip-select automatically.
 *
 * Operation flags:
 *   SPI_WORD_SET(8)       — 8-bit words (matches ESP32 default)
 *   SPI_TRANSFER_MSB      — MSB first (matches ESP32 MSBFIRST)
 *   SPI_OP_MODE_MASTER    — nRF is the master, generates SCLK
 *   (no CPOL/CPHA bits)   — SPI Mode 0: idle-low clock, sample on rise
 *
 * The ESP32 firmware uses SPI_MODE_USED = 0, which is Mode 0, so the
 * flags above are correct.
 * ========================================================================= */
#define SPI_NODE DT_NODELABEL(esp32_slave)

static const struct spi_dt_spec esp32 = SPI_DT_SPEC_GET(
	SPI_NODE,
	SPI_WORD_SET(8) | SPI_TRANSFER_MSB | SPI_OP_MODE_MASTER,
	0 /* extra CS-to-clock delay in nanoseconds */
);

/* =========================================================================
 * READY pin: ESP32 GPIO3 → nRF P1.03
 *
 * The ESP32 firmware drives PIN_READY HIGH just before it calls
 * spi_slave_transmit().  The nRF must not start the SPI transfer until
 * this line goes HIGH; otherwise the slave DMA is not yet armed and the
 * first transaction produces all-zeros on MISO.
 *
 * We construct the gpio_dt_spec manually here (rather than using
 * GPIO_DT_SPEC_GET) so the board overlay stays minimal and readable.
 *
 * In a shipping product you would add a custom YAML binding and express
 * this as a `ready-gpios` property directly on the esp32_slave DT node.
 * ========================================================================= */
static const struct gpio_dt_spec ready_pin = {
	.port     = DEVICE_DT_GET(DT_NODELABEL(gpio1)),
	.pin      = 3,         /* P1.03 on the DK P2 header */
	.dt_flags = GPIO_ACTIVE_HIGH,
};

/* =========================================================================
 * Buffers
 *
 * 4-byte alignment is required for DMA-capable SPIM instances on the
 * nRF54 series — the same constraint the ESP32 firmware notes with
 * `alignas(4)` on its txBuffer / rxBuffer.
 * ========================================================================= */
#define SPI_BUFFER_SIZE   32
#define READY_TIMEOUT_MS  500   /* ESP32 should assert READY within 500 ms */

static __aligned(4) uint8_t tx_buf[SPI_BUFFER_SIZE];
static __aligned(4) uint8_t rx_buf[SPI_BUFFER_SIZE];

/* =========================================================================
 * spi_tour_init  — one-time setup (called on first transaction)
 * ========================================================================= */
static int spi_tour_init(void)
{
	int err;

	/*
	 * spi_is_ready_dt() checks that the SPIM controller is probed and
	 * initialised.  It fails if the overlay was not applied, the pinctrl
	 * is wrong, or CONFIG_SPI=y was not set in prj.conf.
	 *
	 * Arduino equivalent: none — SPI.begin() just works or hangs.
	 */
	if (!spi_is_ready_dt(&esp32)) {
		LOG_ERR("SPI bus %s not ready. "
			"Check overlay, prj.conf CONFIG_SPI=y, and wiring.",
			esp32.bus->name);
		return -ENODEV;
	}

	if (!gpio_is_ready_dt(&ready_pin)) {
		LOG_ERR("GPIO port %s not ready", ready_pin.port->name);
		return -ENODEV;
	}

	/*
	 * Configure P1.03 as a plain digital input.
	 * No pull-down: the ESP32 drives this line actively, so a pull is
	 * not needed in normal operation.  Add GPIO_PULL_DOWN if the READY
	 * line is left floating when the ESP32 is unpowered.
	 */
	err = gpio_pin_configure_dt(&ready_pin, GPIO_INPUT);
	if (err) {
		LOG_ERR("READY GPIO configure failed (%d)", err);
		return err;
	}

	LOG_INF("SPI tour: bus=%s  mode=0  freq=1 MHz  cs=P1.07  ready=P1.0%d",
		esp32.bus->name, ready_pin.pin);

	return 0;
}

/* =========================================================================
 * wait_for_ready  — poll READY GPIO with a timeout
 *
 * The ESP32 sets PIN_READY HIGH inside performSPITransaction() just
 * before blocking on spi_slave_transmit().  This function waits for
 * that rising edge using 1 ms polling — simple but adequate for a
 * learning demo.  For production code use gpio_add_callback() to wake
 * on the interrupt instead of busy-polling.
 * ========================================================================= */
static int wait_for_ready(void)
{
	int64_t deadline = k_uptime_get() + READY_TIMEOUT_MS;

	while (k_uptime_get() < deadline) {
		if (gpio_pin_get_dt(&ready_pin) > 0) {
			return 0; /* ESP32 is armed and waiting */
		}
		k_msleep(1);
	}

	LOG_ERR("Timeout waiting for ESP32 READY (P1.0%d). "
		"Check wiring and that ESP32 firmware is running.",
		ready_pin.pin);
	return -ETIMEDOUT;
}

/* =========================================================================
 * build_tx_packet  — construct the 32-byte command frame
 *
 * The ESP32 firmware (processSPIData) recognises bytes 0-1 == 0xAA 0x55
 * as a "TEST command" and prints a confirmation on its serial monitor.
 * ========================================================================= */
static void build_tx_packet(uint32_t seq)
{
	memset(tx_buf, 0, SPI_BUFFER_SIZE);

	/* Bytes 0-1: TEST command the ESP32 firmware recognises */
	tx_buf[0] = 0xAA;
	tx_buf[1] = 0x55;

	/* Bytes 2-5: our own sequence counter, big-endian */
	tx_buf[2] = (seq >> 24) & 0xFF;
	tx_buf[3] = (seq >> 16) & 0xFF;
	tx_buf[4] = (seq >>  8) & 0xFF;
	tx_buf[5] =  seq        & 0xFF;

	/* Bytes 6-31: ascending test pattern — mirrors the ESP32's pattern */
	for (int i = 6; i < SPI_BUFFER_SIZE; i++) {
		tx_buf[i] = (uint8_t)i;
	}
}

/* =========================================================================
 * parse_rx_packet  — decode the 32-byte response from the ESP32
 *
 * ESP32 prepareSPIResponse() builds:
 *   Bytes 0-3  : ESP32 transaction counter (big-endian uint32)
 *   Byte 4     : sensor identifier = 0xA5
 *   Byte 5     : status = 0x01
 *   Bytes 6-31 : ascending pattern (byte[i] == i)
 * ========================================================================= */
static void parse_rx_packet(uint32_t seq)
{
	uint32_t esp_counter =
		((uint32_t)rx_buf[0] << 24) |
		((uint32_t)rx_buf[1] << 16) |
		((uint32_t)rx_buf[2] <<  8) |
		 (uint32_t)rx_buf[3];

	uint8_t sensor_id = rx_buf[4];
	uint8_t status    = rx_buf[5];

	LOG_INF("--- SPI Transaction %u ---", seq);
	LOG_INF("  ESP32 counter : %u", esp_counter);
	LOG_INF("  Sensor ID     : 0x%02X  (expect 0xA5)", sensor_id);
	LOG_INF("  Status        : 0x%02X  (expect 0x01)", status);

	if (sensor_id == 0xA5 && status == 0x01) {
		LOG_INF("  Response: VALID");
	} else {
		LOG_WRN("  Response: UNEXPECTED — check wiring / READY timing");
		LOG_WRN("  If sensor_id=0x00 the MISO line is floating or the");
		LOG_WRN("  READY handshake started the transfer too early.");
	}

	/* Verify the echo pattern in bytes 6-31 */
	bool pattern_ok = true;

	for (int i = 6; i < SPI_BUFFER_SIZE; i++) {
		if (rx_buf[i] != (uint8_t)i) {
			pattern_ok = false;
			LOG_DBG("  Pattern mismatch at byte %d: got 0x%02X", i, rx_buf[i]);
			break;
		}
	}

	LOG_INF("  Pattern [6-31]: %s", pattern_ok ? "OK" : "MISMATCH");
	LOG_INF("--------------------------");
}

/* =========================================================================
 * spi_tour_transact — public API
 *
 * Called from main.c each loop iteration (when CONFIG_APP_SPI_TOUR=y).
 * ========================================================================= */
static uint32_t tx_seq;
static bool     initialized;

int spi_tour_transact(void)
{
	int err;

	/* Lazy init: set up SPI + READY GPIO on the first call */
	if (!initialized) {
		err = spi_tour_init();
		if (err) {
			return err;
		}
		initialized = true;
	}

	/*
	 * Wait for the ESP32 to signal it is ready to receive.
	 *
	 * The ESP32 loop() calls performSPITransaction() continuously, so
	 * READY should go HIGH within a few milliseconds of the previous
	 * transaction completing.  If you see repeated ETIMEDOUT errors the
	 * most likely cause is a floating or mis-wired READY line.
	 */
	err = wait_for_ready();
	if (err) {
		return err;
	}

	/* Prepare the outgoing frame */
	build_tx_packet(tx_seq);

	/*
	 * spi_buf_set describes a scatter-gather list of memory regions to
	 * transmit or receive.  Here we have one flat buffer in each
	 * direction.  The SPIM DMA can handle multiple non-contiguous buffers
	 * in one transaction, which is useful for protocol headers + payloads.
	 */
	struct spi_buf        tx_bufs[] = {{ .buf = tx_buf, .len = SPI_BUFFER_SIZE }};
	struct spi_buf        rx_bufs[] = {{ .buf = rx_buf, .len = SPI_BUFFER_SIZE }};
	const struct spi_buf_set tx = { .buffers = tx_bufs, .count = 1 };
	const struct spi_buf_set rx = { .buffers = rx_bufs, .count = 1 };

	/*
	 * spi_transceive_dt():
	 *   1. Asserts CS GPIO low         (CS = P1.07, active-low)
	 *   2. Clocks SPI_BUFFER_SIZE bytes full-duplex via DMA
	 *   3. De-asserts CS GPIO high
	 *
	 * This replaces the Arduino sequence:
	 *   digitalWrite(CS, LOW);
	 *   SPI.transfer(txBuf, SPI_BUFFER_SIZE);
	 *   digitalWrite(CS, HIGH);
	 */
	err = spi_transceive_dt(&esp32, &tx, &rx);
	if (err) {
		LOG_ERR("spi_transceive_dt failed (%d). "
			"Check MOSI/MISO/SCK/CS wiring and voltage levels.",
			err);
		return -EIO;
	}

	parse_rx_packet(tx_seq);
	tx_seq++;

	return 0;
}
