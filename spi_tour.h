/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * spi_tour.h — raw SPI master transactions to the ESP32-C3 slave.
 *
 * Arduino mental model
 * --------------------
 * This is the SPI analogue of i2c_tour.c.  Whereas i2c_tour.c used
 * Wire.beginTransmission / Wire.requestFrom under the hood, the SPI
 * equivalent is:
 *
 *   Arduino (ESP32 master)        Zephyr (nRF54LM20 master)
 *   ─────────────────────────     ─────────────────────────────────
 *   SPI.begin()                   spi_is_ready_dt(&esp32)
 *   SPI.beginTransaction(...)     embedded in spi_dt_spec.config
 *   digitalWrite(CS, LOW)         handled by spi_transceive_dt()
 *   SPI.transfer(buf, len)        spi_transceive_dt(&esp32, &tx, &rx)
 *   digitalWrite(CS, HIGH)        handled by spi_transceive_dt()
 *   SPI.endTransaction()          implicit
 *
 * The key difference from I2C: SPI is *full-duplex*.  Every byte clocked
 * out on MOSI simultaneously clocks a byte in on MISO.  There is no
 * address byte — the Chip Select (CS) line selects the device instead.
 *
 * READY handshake
 * ---------------
 * The ESP32 firmware drives GPIO3 HIGH just before it enters
 * spi_slave_transmit().  The nRF must wait for this signal before
 * starting the transfer so the slave's receive buffer is armed.
 * Without it the first transaction will likely produce garbage.
 */

#pragma once

/**
 * Perform one SPI transaction with the ESP32-C3 slave.
 *
 * On the first call this function also initialises the SPI controller
 * and the READY GPIO input.
 *
 * The function sends a 32-byte test command (0xAA 0x55 + counter +
 * ascending pattern) and parses the 32-byte response (ESP32 counter,
 * sensor ID 0xA5, status 0x01, pattern bytes 6-31).
 *
 * @retval  0          Transaction succeeded and response was valid.
 * @retval -ENODEV     SPI bus or GPIO port is not ready.
 * @retval -EIO        spi_transceive_dt() returned an error.
 * @retval -ETIMEDOUT  ESP32 READY pin did not assert within 500 ms.
 */
int spi_tour_transact(void);
