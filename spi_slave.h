/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * spi_slave.h — SPI slave service for DK B.
 *
 * This is the nRF54LM20 Zephyr equivalent of the ESP32-C3 Arduino firmware:
 *
 *   ESP32 (Arduino)                 nRF DK B (Zephyr)
 *   ───────────────────────         ─────────────────────────────────────
 *   spi_slave_initialize()          one-time init inside spi_slave_service()
 *   digitalWrite(READY, HIGH)       gpio_pin_set_dt(&ready_pin, 1)
 *   spi_slave_transmit(...)         spi_transceive_dt() [blocks until master]
 *   digitalWrite(READY, LOW)        gpio_pin_set_dt(&ready_pin, 0)
 *   processSPIData()                parse_rx_packet() — logged over RTT
 *
 * Key difference from the ESP32 firmware:
 *   The ESP32 used its own Arduino SPI slave API.  Here we use Zephyr's
 *   standard spi_transceive_dt() with SPI_OP_MODE_SLAVE — the same
 *   function signature as the master, only the config flags differ.
 *
 * Response frame (matches ESP32 prepareSPIResponse() exactly so DK A
 * can verify correctness against either the ESP32 or DK B):
 *   Bytes 0-3  : transaction counter (big-endian uint32)
 *   Byte  4    : sensor identifier = 0xA5
 *   Byte  5    : status = 0x01
 *   Bytes 6-31 : ascending pattern (byte[i] == i)
 */

#pragma once

/**
 * Service one SPI slave transaction.
 *
 * Arms the response buffer, drives READY HIGH, then blocks in
 * spi_transceive_dt() until DK A asserts CS and clocks the transaction.
 * After the transfer, drives READY LOW and logs the received frame.
 *
 * Call this in a tight loop from main():
 *
 *   while (1) { spi_slave_service(); }
 *
 * @retval  0          Transaction completed successfully.
 * @retval -ENODEV     SPIS device or READY GPIO not ready.
 * @retval -EIO        spi_transceive_dt() returned an error.
 */
int spi_slave_service(void);
