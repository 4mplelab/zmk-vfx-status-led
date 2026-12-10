/*
 * zmk-vfx-status-led: the values in use ("live"), the kept ones (settings "sled/cfg") and the Kconfig
 * defaults. On a split keyboard the central sends the values to the peripheral as a relay event; a
 * peripheral that connects asks the central for them.
 * SPDX-License-Identifier: MIT
 */
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/util.h>

#include <zmk/event_manager.h>
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk/split/central.h> /* zmk_split_central_send_relay_event, used by the relay macro */
#endif

#include <zmk_vfx_status_led/status_led.h>
#include "sled_internal.h"

LOG_MODULE_DECLARE(status_led, CONFIG_ZMK_LOG_LEVEL);

static struct zmk_vfx_status_led_config live, saved;
static bool ready;

void zmk_vfx_status_led_defaults(struct zmk_vfx_status_led_config *o) {
    memset(o, 0, sizeof(*o));
    *o = (struct zmk_vfx_status_led_config){
        .battery_color_high = CONFIG_ZMK_VFX_STATUS_LED_BATTERY_COLOR_HIGH,
        .battery_color_medium = CONFIG_ZMK_VFX_STATUS_LED_BATTERY_COLOR_MEDIUM,
        .battery_color_low = CONFIG_ZMK_VFX_STATUS_LED_BATTERY_COLOR_LOW,
        .battery_color_critical = CONFIG_ZMK_VFX_STATUS_LED_BATTERY_COLOR_CRITICAL,
        .conn_color_connected = CONFIG_ZMK_VFX_STATUS_LED_CONN_COLOR_CONNECTED,
        .conn_color_advertising = CONFIG_ZMK_VFX_STATUS_LED_CONN_COLOR_ADVERTISING,
        .conn_color_disconnected = CONFIG_ZMK_VFX_STATUS_LED_CONN_COLOR_DISCONNECTED,
        .conn_color_usb = CONFIG_ZMK_VFX_STATUS_LED_CONN_COLOR_USB,
        .charge_color = CONFIG_ZMK_VFX_STATUS_LED_CHARGE_COLOR,
        .charge_color_critical = CONFIG_ZMK_VFX_STATUS_LED_CHARGE_COLOR_CRITICAL,
        .charge_color_high = CONFIG_ZMK_VFX_STATUS_LED_CHARGE_COLOR_HIGH,
        .charge_color_medium = CONFIG_ZMK_VFX_STATUS_LED_CHARGE_COLOR_MEDIUM,
        .charge_color_low = CONFIG_ZMK_VFX_STATUS_LED_CHARGE_COLOR_LOW,
        .caps_color = CONFIG_ZMK_VFX_STATUS_LED_CAPS_COLOR,
        .studio_color = CONFIG_ZMK_VFX_STATUS_LED_STUDIO_COLOR,
        .charge_full_color = CONFIG_ZMK_VFX_STATUS_LED_CHARGE_FULL_COLOR,
        .steady_brightness = CONFIG_ZMK_VFX_STATUS_LED_STEADY_BRIGHTNESS,
        .conn_profile_blinks = IS_ENABLED(CONFIG_ZMK_VFX_STATUS_LED_CONN_PROFILE_BLINKS),
        .show_ms = CONFIG_ZMK_VFX_STATUS_LED_SHOW_MS,
        .layer_show_ms = CONFIG_ZMK_VFX_STATUS_LED_LAYER_SHOW_MS,
        .conn_show_ms = CONFIG_ZMK_VFX_STATUS_LED_CONN_SHOW_MS,
        .critical_ms = CONFIG_ZMK_VFX_STATUS_LED_CRITICAL_MS,
        .critical_blinks = CONFIG_ZMK_VFX_STATUS_LED_CRITICAL_BLINKS,
        .critical_repeat_min = CONFIG_ZMK_VFX_STATUS_LED_CRITICAL_REPEAT_MIN,
        .brightness = CONFIG_ZMK_VFX_STATUS_LED_BRIGHTNESS,
        .battery_high = CONFIG_ZMK_VFX_STATUS_LED_BATTERY_HIGH,
        .battery_low = CONFIG_ZMK_VFX_STATUS_LED_BATTERY_LOW,
        .battery_critical = CONFIG_ZMK_VFX_STATUS_LED_BATTERY_CRITICAL,
        .charge_mode = CONFIG_ZMK_VFX_STATUS_LED_CHARGE_MODE,
        .charge_high = CONFIG_ZMK_VFX_STATUS_LED_CHARGE_HIGH,
        .charge_low = CONFIG_ZMK_VFX_STATUS_LED_CHARGE_LOW,
        .charge_critical = CONFIG_ZMK_VFX_STATUS_LED_CHARGE_CRITICAL,
        .layer_mode = CONFIG_ZMK_VFX_STATUS_LED_LAYER_MODE,
        .conn_show_usb = IS_ENABLED(CONFIG_ZMK_VFX_STATUS_LED_CONN_SHOW_USB),
        .layer_peripheral = IS_ENABLED(CONFIG_ZMK_VFX_STATUS_LED_LAYER_PERIPHERAL),
    };
    /* "0x000000, 0x00ff00, …" */
    const char *p = CONFIG_ZMK_VFX_STATUS_LED_LAYER_COLORS;
    for (int i = 0; i < CONFIG_ZMK_VFX_STATUS_LED_LAYER_COUNT && *p; i++) {
        char *end;
        const unsigned long c = strtoul(p, &end, 0);
        if (end == p) {
            break;
        }
        o->layer_colors[i] = c & 0xffffff;
        p = end;
        while (*p == ',' || *p == ' ') {
            p++;
        }
    }
}

static void init_once(void) {
    if (!ready) {
        zmk_vfx_status_led_defaults(&live);
        saved = live;
        ready = true;
    }
}

const struct zmk_vfx_status_led_config *zmk_vfx_status_led_config(void) {
    init_once();
    return &live;
}

/* Keep values in range, so a bad message cannot stop the LED. */
static void clamp(struct zmk_vfx_status_led_config *c) {
    uint32_t *colors[] = {&c->battery_color_high,    &c->battery_color_medium, &c->battery_color_low,
                          &c->battery_color_critical, &c->conn_color_connected, &c->conn_color_advertising,
                          &c->conn_color_disconnected, &c->conn_color_usb,     &c->charge_color,
                          &c->charge_color_critical, &c->charge_color_high, &c->charge_color_medium,
                          &c->charge_color_low, &c->caps_color, &c->studio_color, &c->charge_full_color};
    ARRAY_FOR_EACH(colors, i) { *colors[i] &= 0xffffff; }
    ARRAY_FOR_EACH(c->layer_colors, i) { c->layer_colors[i] &= 0xffffff; }
    c->show_ms = CLAMP(c->show_ms, 100, 10000);
    c->layer_show_ms = CLAMP(c->layer_show_ms, 50, 5000);
    c->conn_show_ms = CLAMP(c->conn_show_ms, 100, 10000);
    c->critical_ms = CLAMP(c->critical_ms, 50, 5000);
    c->critical_blinks = CLAMP(c->critical_blinks, 1, 10);
    c->critical_repeat_min = MIN(c->critical_repeat_min, 120);
    memset(c->reserved, 0, sizeof(c->reserved));
    c->brightness = CLAMP(c->brightness, 1, 100);
    c->steady_brightness = CLAMP(c->steady_brightness, 1, 100);
    /* Levels in order: critical < low < high (high 2-100, low 1-99, critical 0-98). */
    c->battery_high = CLAMP(c->battery_high, 2, 100);
    c->battery_low = CLAMP(c->battery_low, 1, c->battery_high - 1);
    c->battery_critical = MIN(c->battery_critical, c->battery_low - 1);
    c->charge_high = CLAMP(c->charge_high, 2, 100);
    c->charge_low = CLAMP(c->charge_low, 1, c->charge_high - 1);
    c->charge_critical = MIN(c->charge_critical, c->charge_low - 1);
    c->charge_mode = MIN(c->charge_mode, ZMK_VFX_STATUS_LED_CHARGE_ONE_COLOR);
    c->layer_mode = MIN(c->layer_mode, ZMK_VFX_STATUS_LED_LAYER_NUMBER);
}

static int store(void) {
#if IS_ENABLED(CONFIG_SETTINGS)
    struct zmk_vfx_status_led_config def;
    zmk_vfx_status_led_defaults(&def);
    /* Back at the defaults: nothing to keep. */
    const int rc = memcmp(&live, &def, sizeof(def)) == 0 ? settings_delete("sled/cfg")
                                                          : settings_save_one("sled/cfg", &live, sizeof(live));
    if (rc) {
        LOG_ERR("status LED: saving failed (%d)", rc);
        return rc;
    }
#endif
    saved = live;
    return 0;
}

/* ---- split: the central sends, the peripheral asks when it connects ---- */

enum relay_op { RELAY_APPLY = 0, RELAY_SAVE = 1 };

#if IS_ENABLED(CONFIG_ZMK_VFX_STATUS_LED_SPLIT_RELAY)
struct sled_relay_config {
    uint8_t source;
    uint8_t op;
    struct zmk_vfx_status_led_config cfg;
};
struct sled_relay_ask {
    uint8_t source;
};
struct sled_relay_cmd {
    uint8_t source;
    uint8_t cmd;
    uint8_t arg;
};
ZMK_EVENT_DECLARE(sled_relay_config);
ZMK_EVENT_DECLARE(sled_relay_ask);
ZMK_EVENT_DECLARE(sled_relay_cmd);
ZMK_EVENT_IMPL(sled_relay_config);
ZMK_EVENT_IMPL(sled_relay_ask);
ZMK_EVENT_IMPL(sled_relay_cmd);
ZMK_RELAY_EVENT_CENTRAL_TO_PERIPHERAL(sled_relay_config, Slc, source)
ZMK_RELAY_EVENT_PERIPHERAL_TO_CENTRAL(sled_relay_ask, Sla, source)
ZMK_RELAY_EVENT_CENTRAL_TO_PERIPHERAL(sled_relay_cmd, Sld, source)

static void send_now(const struct zmk_vfx_status_led_config *cfg, uint8_t op) {
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    raise_sled_relay_config(
        (struct sled_relay_config){.source = ZMK_RELAY_EVENT_SOURCE_SELF, .op = op, .cfg = *cfg});
#else
    ARG_UNUSED(cfg);
    ARG_UNUSED(op);
#endif
}

/*
 * The live values go to the peripheral a moment after the last change: quick changes from Studio (clicks,
 * sliders) become one message instead of one each, which would crowd the split link and the Studio one.
 */
static bool relay_save;
static void relay_work_cb(struct k_work *w) {
    ARG_UNUSED(w);
    const bool save = relay_save;
    relay_save = false;
    send_now(&live, save ? RELAY_SAVE : RELAY_APPLY);
}
static K_WORK_DELAYABLE_DEFINE(relay_work, relay_work_cb);

static void send(const struct zmk_vfx_status_led_config *cfg, uint8_t op) {
    if (cfg != &live) { /* the kept values (to a peripheral that connected): at once */
        send_now(cfg, op);
        return;
    }
    relay_save |= op == RELAY_SAVE;
    k_work_reschedule(&relay_work, K_MSEC(150));
}

void sled_send_cmd(uint8_t cmd, uint8_t arg) {
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    raise_sled_relay_cmd((struct sled_relay_cmd){.source = ZMK_RELAY_EVENT_SOURCE_SELF, .cmd = cmd, .arg = arg});
#else
    ARG_UNUSED(cmd);
    ARG_UNUSED(arg);
#endif
}
#else
static void send(const struct zmk_vfx_status_led_config *cfg, uint8_t op) {
    ARG_UNUSED(cfg);
    ARG_UNUSED(op);
}

void sled_send_cmd(uint8_t cmd, uint8_t arg) {
    ARG_UNUSED(cmd);
    ARG_UNUSED(arg);
}
#endif

int zmk_vfx_status_led_set(const struct zmk_vfx_status_led_config *cfg, bool persist) {
    init_once();
    live = *cfg;
    clamp(&live);
    zmk_vfx_status_led_config_changed();
    send(&live, persist ? RELAY_SAVE : RELAY_APPLY);
    return persist ? store() : 0;
}

int zmk_vfx_status_led_save(void) {
    init_once();
    send(&live, RELAY_SAVE);
    return store();
}

int zmk_vfx_status_led_discard(void) {
    init_once();
    live = saved;
    zmk_vfx_status_led_config_changed();
    send(&live, RELAY_SAVE); /* the peripheral may have kept other values meanwhile */
    return 0;
}

bool zmk_vfx_status_led_unsaved(void) {
    init_once();
    return memcmp(&live, &saved, sizeof(live)) != 0;
}

#if IS_ENABLED(CONFIG_ZMK_VFX_STATUS_LED_SPLIT_RELAY)
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
ZMK_RELAY_EVENT_HANDLE(sled_relay_ask, Sla, source)
/* A peripheral connected: give it the kept values, then the live ones if they differ. */
static int on_ask(const zmk_event_t *eh) {
    if (as_sled_relay_ask(eh) == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    init_once();
    send(&saved, RELAY_SAVE);
    if (zmk_vfx_status_led_unsaved()) {
        send(&live, RELAY_APPLY);
    }
    sled_peripheral_connected();
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(sled_ask, on_ask);
ZMK_SUBSCRIPTION(sled_ask, sled_relay_ask);
#else
#include <zmk/events/split_peripheral_status_changed.h>
ZMK_RELAY_EVENT_HANDLE(sled_relay_config, Slc, source)
static int on_config(const zmk_event_t *eh) {
    const struct sled_relay_config *ev = as_sled_relay_config(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    if (ev->op == RELAY_SAVE && memcmp(&ev->cfg, &saved, sizeof(saved)) == 0 &&
        memcmp(&ev->cfg, &live, sizeof(live)) == 0) {
        return ZMK_EV_EVENT_HANDLED; /* nothing new: no flash write */
    }
    zmk_vfx_status_led_set(&ev->cfg, ev->op == RELAY_SAVE);
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(sled_config, on_config);
ZMK_SUBSCRIPTION(sled_config, sled_relay_config);

ZMK_RELAY_EVENT_HANDLE(sled_relay_cmd, Sld, source)
static int on_cmd(const zmk_event_t *eh) {
    const struct sled_relay_cmd *ev = as_sled_relay_cmd(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    sled_on_cmd(ev->cmd, ev->arg);
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(sled_cmd, on_cmd);
ZMK_SUBSCRIPTION(sled_cmd, sled_relay_cmd);

static int on_peripheral_status(const zmk_event_t *eh) {
    const struct zmk_split_peripheral_status_changed *ev = as_zmk_split_peripheral_status_changed(eh);
    if (ev != NULL && ev->connected) {
        raise_sled_relay_ask((struct sled_relay_ask){.source = ZMK_RELAY_EVENT_SOURCE_SELF});
    }
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(sled_peripheral_status, on_peripheral_status);
ZMK_SUBSCRIPTION(sled_peripheral_status, zmk_split_peripheral_status_changed);
#endif
#endif

/* ---- settings: "sled/cfg" ---- */

#if IS_ENABLED(CONFIG_SETTINGS)
static int sled_settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    if (strcmp(name, "cfg") != 0) {
        return -ENOENT;
    }
    init_once();
    if (len != sizeof(saved)) {
        LOG_WRN("status LED: saved values have another size (%d), using the defaults", len);
        return 0;
    }
    struct zmk_vfx_status_led_config c;
    if (read_cb(cb_arg, &c, sizeof(c)) == sizeof(c)) {
        clamp(&c);
        live = saved = c;
    }
    return 0;
}

static int sled_settings_commit(void) {
    zmk_vfx_status_led_config_changed();
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(sled, "sled", NULL, sled_settings_set, sled_settings_commit, NULL);
#endif
