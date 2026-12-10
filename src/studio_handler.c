/*
 * ZMK Studio custom subsystem "keeb__status_led": read and change the status LED's values.
 * Needs Studio unlocked (secured), like the keymap.
 * SPDX-License-Identifier: MIT
 */
#include <string.h>

#include <pb_decode.h>
#include <pb_encode.h>
#include <keeb/status_led/status_led.pb.h>
#include <zmk/studio/custom.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <zmk_vfx_status_led/status_led.h>

LOG_MODULE_DECLARE(status_led, CONFIG_ZMK_LOG_LEVEL);

BUILD_ASSERT(CONFIG_ZMK_VFX_STATUS_LED_LAYER_COUNT <= 16, "status_led.options: layer_colors max_count is 16");

static struct zmk_rpc_custom_subsystem_meta status_led_meta = {
    ZMK_RPC_CUSTOM_SUBSYSTEM_UI_URLS("https://4mple-keeb-studio.pages.dev/"),
    .security = ZMK_STUDIO_RPC_HANDLER_SECURED,
};

static bool status_led_handle(const zmk_custom_CallRequest *raw, pb_callback_t *encode_response);
ZMK_RPC_CUSTOM_SUBSYSTEM(keeb__status_led, &status_led_meta, status_led_handle);
ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(keeb__status_led, keeb_status_led_Response);

static void error(keeb_status_led_Response *resp, const char *message) {
    resp->which_response_type = keeb_status_led_Response_error_tag;
    strncpy(resp->response_type.error.message, message, sizeof(resp->response_type.error.message) - 1);
}

static void to_wire(const struct zmk_vfx_status_led_config *c, keeb_status_led_Config *out) {
    *out = (keeb_status_led_Config){
        .brightness = c->brightness, .show_ms = c->show_ms,
        .battery_high = c->battery_high, .battery_low = c->battery_low, .battery_critical = c->battery_critical,
        .battery_color_high = c->battery_color_high, .battery_color_medium = c->battery_color_medium,
        .battery_color_low = c->battery_color_low, .battery_color_critical = c->battery_color_critical,
        .conn_color_connected = c->conn_color_connected, .conn_color_advertising = c->conn_color_advertising,
        .conn_color_disconnected = c->conn_color_disconnected, .conn_color_usb = c->conn_color_usb,
        .conn_show_usb = c->conn_show_usb, .charge_mode = (keeb_status_led_ChargeMode)c->charge_mode,
        .charge_color = c->charge_color, .charge_high = c->charge_high, .charge_low = c->charge_low,
        .charge_critical = c->charge_critical, .charge_color_critical = c->charge_color_critical,
        .charge_color_high = c->charge_color_high, .charge_color_medium = c->charge_color_medium,
        .charge_color_low = c->charge_color_low, .layer_peripheral = c->layer_peripheral,
        .conn_show_ms = c->conn_show_ms, .critical_ms = c->critical_ms, .critical_blinks = c->critical_blinks,
        .critical_repeat_min = c->critical_repeat_min, .caps_color = c->caps_color,
        .studio_color = c->studio_color, .charge_full_color = c->charge_full_color,
        .steady_brightness = c->steady_brightness, .conn_profile_blinks = c->conn_profile_blinks,
        .layer_mode = (keeb_status_led_LayerMode)c->layer_mode, .layer_show_ms = c->layer_show_ms,
        .layer_colors_count = CONFIG_ZMK_VFX_STATUS_LED_LAYER_COUNT,
    };
    memcpy(out->layer_colors, c->layer_colors, sizeof(c->layer_colors));
}

static void from_wire(const keeb_status_led_Config *w, struct zmk_vfx_status_led_config *c) {
    memset(c, 0, sizeof(*c));
    *c = (struct zmk_vfx_status_led_config){
        .brightness = MIN(w->brightness, 100), .show_ms = MIN(w->show_ms, UINT16_MAX),
        .battery_high = MIN(w->battery_high, 100), .battery_low = MIN(w->battery_low, 100),
        .battery_critical = MIN(w->battery_critical, 100),
        .battery_color_high = w->battery_color_high, .battery_color_medium = w->battery_color_medium,
        .battery_color_low = w->battery_color_low, .battery_color_critical = w->battery_color_critical,
        .conn_color_connected = w->conn_color_connected, .conn_color_advertising = w->conn_color_advertising,
        .conn_color_disconnected = w->conn_color_disconnected, .conn_color_usb = w->conn_color_usb,
        .conn_show_usb = w->conn_show_usb, .charge_mode = (uint8_t)w->charge_mode,
        .charge_color = w->charge_color, .charge_high = MIN(w->charge_high, 100),
        .charge_low = MIN(w->charge_low, 100), .charge_critical = MIN(w->charge_critical, 100),
        .charge_color_critical = w->charge_color_critical, .charge_color_high = w->charge_color_high,
        .charge_color_medium = w->charge_color_medium, .charge_color_low = w->charge_color_low,
        .layer_peripheral = w->layer_peripheral, .conn_show_ms = MIN(w->conn_show_ms, UINT16_MAX),
        .critical_ms = MIN(w->critical_ms, UINT16_MAX), .critical_blinks = MIN(w->critical_blinks, 10),
        .critical_repeat_min = MIN(w->critical_repeat_min, 120), .caps_color = w->caps_color,
        .studio_color = w->studio_color, .charge_full_color = w->charge_full_color,
        .steady_brightness = MIN(w->steady_brightness, 100), .conn_profile_blinks = w->conn_profile_blinks,
        .layer_mode = (uint8_t)w->layer_mode,
        .layer_show_ms = MIN(w->layer_show_ms, UINT16_MAX),
    };
    for (pb_size_t i = 0; i < w->layer_colors_count && i < CONFIG_ZMK_VFX_STATUS_LED_LAYER_COUNT; i++) {
        c->layer_colors[i] = w->layer_colors[i];
    }
}

static bool status_led_handle(const zmk_custom_CallRequest *raw, pb_callback_t *encode_response) {
    keeb_status_led_Response *resp =
        ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(keeb__status_led, encode_response);
    /* On the Studio RPC thread's stack (6 KB on LisM): static would cost RAM all the time. */
    keeb_status_led_Request req = keeb_status_led_Request_init_zero;
    struct zmk_vfx_status_led_config c, def;
    pb_istream_t stream = pb_istream_from_buffer(raw->payload.bytes, raw->payload.size);
    if (!pb_decode(&stream, keeb_status_led_Request_fields, &req)) {
        error(resp, "Failed to decode request");
        return true;
    }
    int rc = 0;
    switch (req.which_request_type) {
    case keeb_status_led_Request_get_tag:
        break;
    case keeb_status_led_Request_set_tag:
        from_wire(&req.request_type.set.config, &c);
        rc = zmk_vfx_status_led_set(&c, req.request_type.set.persist);
        break;
    case keeb_status_led_Request_reset_tag:
        zmk_vfx_status_led_defaults(&c);
        rc = zmk_vfx_status_led_set(&c, req.request_type.reset.persist);
        break;
    case keeb_status_led_Request_save_tag:
        rc = zmk_vfx_status_led_save();
        break;
    case keeb_status_led_Request_discard_tag:
        rc = zmk_vfx_status_led_discard();
        break;
    case keeb_status_led_Request_preview_tag:
        zmk_vfx_status_led_preview((enum zmk_vfx_status_led_preview)req.request_type.preview.target);
        break;
    default:
        error(resp, "Unsupported request");
        return true;
    }
    if (rc) {
        error(resp, "Failed to save");
        return true;
    }
    /* The defaults only for Get and Reset (they do not change): half the answer, which goes over BLE. */
    const bool with_defaults = req.which_request_type == keeb_status_led_Request_get_tag ||
                               req.which_request_type == keeb_status_led_Request_reset_tag;
    resp->which_response_type = keeb_status_led_Response_state_tag;
    keeb_status_led_State *st = &resp->response_type.state;
    *st = (keeb_status_led_State){
        .has_current = true,
        .has_defaults = with_defaults,
        .has_info = true,
        .info = {.pwm = zmk_vfx_status_led_has_pwm(),
                 .charge_input = zmk_vfx_status_led_has_charge_input(),
                 .charging = zmk_vfx_status_led_is_charging(),
                 .layer_count = CONFIG_ZMK_VFX_STATUS_LED_LAYER_COUNT,
                 .split = IS_ENABLED(CONFIG_ZMK_SPLIT),
                 .caps = zmk_vfx_status_led_has_caps(),
                 .charge_full = zmk_vfx_status_led_has_charge_full()},
        .has_unsaved_changes = zmk_vfx_status_led_unsaved(),
    };
    to_wire(zmk_vfx_status_led_config(), &st->current);
    if (with_defaults) {
        zmk_vfx_status_led_defaults(&def);
        to_wire(&def, &st->defaults);
    }
    return true;
}
