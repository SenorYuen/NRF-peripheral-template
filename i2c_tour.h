/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * A tiny "open the hood" helper: talk to the MAX3010x with the raw I2C
 * register API that a Zephyr sensor driver uses internally. The streaming
 * loop in main.c then switches to the portable sensor API.
 */

#pragma once

#include <zephyr/device.h>

/**
 * Read PART_ID (0xFF) and REV_ID (0xFE) over I2C and print what we found.
 *
 * @retval 0       The chip ACKed and PART_ID is a known MAX30101/MAX30102.
 * @retval -ENODEV The I2C bus was not ready.
 * @retval -EIO    The chip did not ACK (wiring, address, or voltage).
 * @retval -ENOTSUP PART_ID is something else (often a MAX30100).
 */
int i2c_tour_identify(const struct device *sensor);
