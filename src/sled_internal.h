/*
 * zmk-vfx-status-led: between status_led.c (what is shown) and config.c (values and the split relay).
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdint.h>

/* Small messages from the central to the peripheral. */
enum sled_cmd {
    SLED_CMD_LAYER = 0,   /* arg: the layer to show, SLED_NO_LAYER while idle */
    SLED_CMD_PREVIEW = 1, /* arg: enum zmk_vfx_status_led_preview */
};
#define SLED_NO_LAYER 0xff

/* config.c: send to the peripheral (nothing without the split relay or on the peripheral). */
void sled_send_cmd(uint8_t cmd, uint8_t arg);

/* status_led.c: a message from the central (peripheral), and a peripheral that connected (central). */
void sled_on_cmd(uint8_t cmd, uint8_t arg);
void sled_peripheral_connected(void);
