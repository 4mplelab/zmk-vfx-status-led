/*
 * zmk-vfx-status-led: one RGB status LED for battery, connection, layer and charging.
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum zmk_vfx_status_led_charge_mode {
    ZMK_VFX_STATUS_LED_CHARGE_OFF = 0,
    ZMK_VFX_STATUS_LED_CHARGE_BY_LEVEL = 1,
    ZMK_VFX_STATUS_LED_CHARGE_ONE_COLOR = 2,
};

enum zmk_vfx_status_led_layer_mode {
    ZMK_VFX_STATUS_LED_LAYER_OFF = 0,
    ZMK_VFX_STATUS_LED_LAYER_STEADY = 1, /* on while the layer is the highest active */
    ZMK_VFX_STATUS_LED_LAYER_FLASH = 2,  /* shown for layer_show_ms when switched to it */
    ZMK_VFX_STATUS_LED_LAYER_NUMBER = 3,  /* blink the layer number, layer_show_ms each */
};

/* Everything that can be changed. Colors 0xRRGGBB, levels percent. Kept as is in settings and sent as
 * is to the peripheral, so only append fields (a size change drops the saved values). */
struct zmk_vfx_status_led_config {
    uint32_t battery_color_high, battery_color_medium, battery_color_low, battery_color_critical;
    uint32_t conn_color_connected, conn_color_advertising, conn_color_disconnected, conn_color_usb;
    uint32_t charge_color, charge_color_critical;
    uint32_t charge_color_high, charge_color_medium, charge_color_low;
    uint32_t caps_color;        /* while Caps Lock is on (0: not shown) */
    uint32_t studio_color;      /* while ZMK Studio is unlocked (0: not shown) */
    uint32_t charge_full_color; /* charged (CHARGE_EXTERNAL boards that know it; 0: not shown) */
    uint32_t layer_colors[CONFIG_ZMK_VFX_STATUS_LED_LAYER_COUNT];
    uint16_t show_ms, layer_show_ms; /* show_ms: the battery */
    uint16_t conn_show_ms, critical_ms; /* critical_ms: one blink */
    uint8_t brightness;
    uint8_t battery_high, battery_low, battery_critical;
    uint8_t charge_mode, charge_high, charge_low, charge_critical;
    uint8_t layer_mode;
    uint8_t critical_blinks;     /* blinks when the battery is critical */
    uint8_t critical_repeat_min; /* again every … minutes while critical, 0: once */
    uint8_t steady_brightness;   /* percent, for the colors kept on (charging, layer, Caps Lock, Studio) */
    bool conn_show_usb;
    bool layer_peripheral;    /* also show the layer on the peripheral (the central sends it) */
    bool conn_profile_blinks; /* connection: blink the BLE profile number (1-5) instead of one long show */
    uint8_t reserved[1];      /* 0; no padding, so the values compare with memcmp */
};

/* What can be shown on request (to try the colors). */
enum zmk_vfx_status_led_preview {
    ZMK_VFX_STATUS_LED_PREVIEW_BATTERY = 0,
    ZMK_VFX_STATUS_LED_PREVIEW_CONNECTION = 1,
    ZMK_VFX_STATUS_LED_PREVIEW_CHARGING = 2,
    ZMK_VFX_STATUS_LED_PREVIEW_CRITICAL = 3,
};

/* The values in use, and the Kconfig defaults. */
const struct zmk_vfx_status_led_config *zmk_vfx_status_led_config(void);
void zmk_vfx_status_led_defaults(struct zmk_vfx_status_led_config *out);

/* Change the values: clamped, applied at once, sent to the peripheral. persist: also keep them. */
int zmk_vfx_status_led_set(const struct zmk_vfx_status_led_config *cfg, bool persist);
int zmk_vfx_status_led_save(void);
int zmk_vfx_status_led_discard(void); /* back to the kept values */
bool zmk_vfx_status_led_unsaved(void);

/* Redraw (the values changed). */
void zmk_vfx_status_led_config_changed(void);

/* Show now, as at boot. */
void zmk_vfx_status_led_show_battery(void);
void zmk_vfx_status_led_show_connection(void);

/* Show once, to try the colors. The central also asks the peripheral to show it. */
void zmk_vfx_status_led_preview(enum zmk_vfx_status_led_preview what);

/* Boards that know the charging state in their own code (CONFIG_ZMK_VFX_STATUS_LED_CHARGE_EXTERNAL,
 * e.g. a charger on I2C) report it here. */
void zmk_vfx_status_led_set_charging(bool charging);
/* Same boards: charging has finished (charge_full_color while true and not charging). */
void zmk_vfx_status_led_set_charge_full(bool full);

/* What this half can do. */
bool zmk_vfx_status_led_has_pwm(void);
bool zmk_vfx_status_led_has_charge_input(void);
bool zmk_vfx_status_led_is_charging(void);
bool zmk_vfx_status_led_has_caps(void);        /* Caps Lock is known (CONFIG_ZMK_HID_INDICATORS, central) */
bool zmk_vfx_status_led_has_charge_full(void); /* charged is known (CHARGE_EXTERNAL) */
