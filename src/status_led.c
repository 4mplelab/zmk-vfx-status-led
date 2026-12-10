/*
 * zmk-vfx-status-led: one RGB status LED.
 *
 * - Indications (battery at boot, connection at boot and on change, critical battery, layer) are
 *   queued and shown one after another, then the LED goes back to its steady color.
 * - The steady color is the charging color while charging, else the layer color (layer mode "steady"),
 *   else off. Sleep turns everything off; idle drops the layer color.
 * - The layer is known only on the central. With layer_peripheral the central sends it (SLED_NO_LAYER
 *   while idle) and the peripheral shows it the same way.
 * - No thread of its own: a delayable work item on the system workqueue steps through the queue.
 * - The LED is driven with the LED API (led_set_brightness_dt): a gpio-leds LED shows 8 colors, a
 *   pwm-leds LED mixes channels and dims.
 *
 * The indications follow caksoylar/zmk-rgbled-widget (MIT, Cem Aksoylar), rewritten for runtime
 * values, a steady color, PWM and no threads.
 * SPDX-License-Identifier: MIT
 */
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/led.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <zmk/battery.h>
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/events/battery_state_changed.h>

#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#define SLED_CENTRAL 1
#include <zmk/endpoints.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/keymap.h>
#if IS_ENABLED(CONFIG_ZMK_BLE)
#include <zmk/ble.h>
#include <zmk/events/ble_active_profile_changed.h>
#endif
#else
#define SLED_CENTRAL 0
#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE)
#include <zmk/events/split_peripheral_status_changed.h>
#include <zmk/split/bluetooth/peripheral.h>
#endif
#endif

#include <zmk_vfx_status_led/status_led.h>

/* The battery level, 0 without battery reporting (nothing battery is then shown). */
static uint8_t battery_level(void) {
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
    return zmk_battery_state_of_charge();
#else
    return 0;
#endif
}
#include "sled_internal.h"

LOG_MODULE_REGISTER(status_led, CONFIG_ZMK_LOG_LEVEL);

BUILD_ASSERT(DT_NODE_EXISTS(DT_ALIAS(led_red)) && DT_NODE_EXISTS(DT_ALIAS(led_green)) &&
                 DT_NODE_EXISTS(DT_ALIAS(led_blue)),
             "zmk-vfx-status-led needs the aliases led-red, led-green and led-blue");

/* ---- output ---- */

static const struct led_dt_spec leds[3] = {
    LED_DT_SPEC_GET(DT_ALIAS(led_red)),
    LED_DT_SPEC_GET(DT_ALIAS(led_green)),
    LED_DT_SPEC_GET(DT_ALIAS(led_blue)),
};

#define IS_PWM(alias) DT_NODE_HAS_COMPAT(DT_PARENT(DT_ALIAS(alias)), pwm_leds)

bool zmk_vfx_status_led_has_pwm(void) { return IS_PWM(led_red) || IS_PWM(led_green) || IS_PWM(led_blue); }

static int8_t shown[3] = {-1, -1, -1};

/* 0xRRGGBB at a brightness (percent). A gpio-leds channel is on for any level above 0. */
static void set_color_at(uint32_t rgb, uint8_t brightness) {
    for (int i = 0; i < 3; i++) {
        const uint32_t c = (rgb >> (16 - 8 * i)) & 0xff;
        int8_t level = c * brightness / 255;
        if (c > 0 && level == 0) {
            level = 1;
        }
        if (shown[i] != level) {
            led_set_brightness_dt(&leds[i], level);
            shown[i] = level;
        }
    }
}

/* Indications at the brightness; the colors kept on at steady_brightness (dimmer, to save the battery). */
static void set_color(uint32_t rgb) { set_color_at(rgb, zmk_vfx_status_led_config()->brightness); }
static void set_steady(uint32_t rgb) { set_color_at(rgb, zmk_vfx_status_led_config()->steady_brightness); }

/* ---- charging input (a chg_stat node, raw low = charging; or the board's code) ---- */

#define CHG_NODE DT_NODELABEL(chg_stat)
#define HAS_CHG DT_NODE_HAS_STATUS(CHG_NODE, okay)

static atomic_t charging = ATOMIC_INIT(0);

bool zmk_vfx_status_led_has_charge_input(void) {
    return HAS_CHG || IS_ENABLED(CONFIG_ZMK_VFX_STATUS_LED_CHARGE_EXTERNAL);
}
bool zmk_vfx_status_led_is_charging(void) { return atomic_get(&charging); }

static atomic_t charge_full = ATOMIC_INIT(0);
bool zmk_vfx_status_led_has_charge_full(void) { return IS_ENABLED(CONFIG_ZMK_VFX_STATUS_LED_CHARGE_EXTERNAL); }

/* Caps Lock and Studio unlocked (central): kept on in their colors. */
static atomic_t caps_on = ATOMIC_INIT(0), studio_unlocked = ATOMIC_INIT(0);
bool zmk_vfx_status_led_has_caps(void) {
#if SLED_CENTRAL && IS_ENABLED(CONFIG_ZMK_HID_INDICATORS)
    return true;
#else
    return false;
#endif
}

/* ---- queue of indications, stepped by one work item ---- */

struct item {
    uint32_t color;
    uint16_t on_ms;
    uint16_t off_ms;
};

#define QUEUE_LEN 16
static struct item queue[QUEUE_LEN];
static uint8_t q_head, q_count;
static struct k_spinlock q_lock;

enum phase { PHASE_IDLE, PHASE_ON, PHASE_OFF };
static enum phase phase = PHASE_IDLE;
static uint16_t current_off_ms;

static bool started;
static atomic_t asleep = ATOMIC_INIT(0);
static atomic_t idle = ATOMIC_INIT(0);

static void step(struct k_work *w);
static K_WORK_DELAYABLE_DEFINE(step_work, step);

static void put(uint32_t color, uint16_t on_ms, uint16_t off_ms) {
    if (color == 0 || atomic_get(&asleep)) {
        return;
    }
    K_SPINLOCK(&q_lock) {
        if (q_count < QUEUE_LEN) {
            queue[(q_head + q_count++) % QUEUE_LEN] =
                (struct item){.color = color, .on_ms = on_ms, .off_ms = off_ms};
        }
    }
    k_work_schedule(&step_work, K_NO_WAIT); /* no-op while an item is running */
}

static uint32_t battery_color(uint8_t level) {
    const struct zmk_vfx_status_led_config *c = zmk_vfx_status_led_config();
    if (level >= c->battery_high) {
        return c->battery_color_high;
    }
    return level >= c->battery_low ? c->battery_color_medium : c->battery_color_low;
}

/* The color while charging, 0 for none. */
static uint32_t charging_color(void) {
    const struct zmk_vfx_status_led_config *c = zmk_vfx_status_led_config();
    const uint8_t level = battery_level();
    switch (c->charge_mode) {
    case ZMK_VFX_STATUS_LED_CHARGE_BY_LEVEL:
        if (level < c->charge_critical) {
            return c->charge_color_critical;
        }
        if (level >= c->charge_high) {
            return c->charge_color_high;
        }
        return level >= c->charge_low ? c->charge_color_medium : c->charge_color_low;
    case ZMK_VFX_STATUS_LED_CHARGE_ONE_COLOR:
        return c->charge_color;
    default:
        return 0;
    }
}

/* ---- layer: the central's own, or the one the central sent ---- */

#if SLED_CENTRAL
static uint8_t layer_now(void) { return atomic_get(&idle) ? SLED_NO_LAYER : zmk_keymap_highest_layer_active(); }
#else
static uint8_t remote_layer = SLED_NO_LAYER;
static uint8_t layer_now(void) {
    return zmk_vfx_status_led_config()->layer_peripheral ? remote_layer : SLED_NO_LAYER;
}
#endif

static uint32_t layer_color(uint8_t layer) {
    return layer < CONFIG_ZMK_VFX_STATUS_LED_LAYER_COUNT ? zmk_vfx_status_led_config()->layer_colors[layer] : 0;
}

static uint32_t steady_color(void) {
    const struct zmk_vfx_status_led_config *c = zmk_vfx_status_led_config();
    if (atomic_get(&asleep)) {
        return 0;
    }
    /* The one that matters most first: Studio unlocked, Caps Lock, charging, charged, the layer. */
    if (atomic_get(&studio_unlocked) && c->studio_color) {
        return c->studio_color;
    }
    if (atomic_get(&caps_on) && c->caps_color) {
        return c->caps_color;
    }
    if (atomic_get(&charging) && charging_color() != 0) {
        return charging_color();
    }
    if (!atomic_get(&charging) && atomic_get(&charge_full) && c->charge_full_color) {
        return c->charge_full_color;
    }
    if (c->layer_mode == ZMK_VFX_STATUS_LED_LAYER_STEADY) {
        return layer_color(layer_now());
    }
    return 0;
}

static void step(struct k_work *w) {
    ARG_UNUSED(w);
    if (phase == PHASE_ON) {
        set_color(0);
        phase = PHASE_OFF;
        k_work_schedule(&step_work, K_MSEC(current_off_ms));
        K_SPINLOCK(&q_lock) {
            if (q_count > 0) { /* emptied when going to sleep */
                q_head = (q_head + 1) % QUEUE_LEN;
                q_count--;
            }
        }
        return;
    }
    bool next = false;
    struct item it;
    K_SPINLOCK(&q_lock) {
        if (q_count > 0 && !atomic_get(&asleep)) {
            it = queue[q_head];
            next = true;
        }
    }
    if (!next) {
        phase = PHASE_IDLE;
        set_steady(steady_color());
        return;
    }
    phase = PHASE_ON;
    current_off_ms = it.off_ms;
    set_color(it.color);
    k_work_schedule(&step_work, K_MSEC(it.on_ms));
}

#if SLED_CENTRAL
static void send_layer(bool always);
#endif

/* Redraw the steady color (between indications it is shown at once). */
void zmk_vfx_status_led_config_changed(void) {
    k_work_schedule(&step_work, K_NO_WAIT);
#if SLED_CENTRAL
    if (started) {
        send_layer(false); /* layer_peripheral or the layer mode may have changed */
    }
#endif
}

/* ---- what is shown ---- */

static uint8_t battery_tries;
static void battery_work_cb(struct k_work *w);
static K_WORK_DELAYABLE_DEFINE(battery_work, battery_work_cb);

/* The level can still be 0 just after boot: try again for a second. */
static void battery_work_cb(struct k_work *w) {
    ARG_UNUSED(w);
    const uint8_t level = battery_level();
    if (level == 0 && battery_tries++ < 10) {
        k_work_schedule(&battery_work, K_MSEC(100));
        return;
    }
    if (level > 0) {
        LOG_INF("battery %d%%", level);
        const struct zmk_vfx_status_led_config *c = zmk_vfx_status_led_config();
        put(battery_color(level), c->show_ms, CONFIG_ZMK_VFX_STATUS_LED_INTERVAL_MS);
    }
}

void zmk_vfx_status_led_show_battery(void) {
    battery_tries = 0;
    k_work_schedule(&battery_work, K_NO_WAIT);
}

static uint32_t connection_color(void) {
    const struct zmk_vfx_status_led_config *c = zmk_vfx_status_led_config();
#if SLED_CENTRAL
    switch (zmk_endpoint_get_selected().transport) {
    case ZMK_TRANSPORT_USB:
        if (c->conn_show_usb) {
            return c->conn_color_usb;
        }
        __fallthrough;
    case ZMK_TRANSPORT_BLE:
#if IS_ENABLED(CONFIG_ZMK_BLE)
        return c->conn_color_connected;
#endif
    default:
#if IS_ENABLED(CONFIG_ZMK_BLE)
        if (zmk_endpoint_get_preferred_transport() != ZMK_TRANSPORT_NONE &&
            zmk_ble_active_profile_is_open()) {
            return c->conn_color_advertising;
        }
#endif
        return c->conn_color_disconnected;
    }
#elif IS_ENABLED(CONFIG_ZMK_SPLIT_BLE)
    return zmk_split_bt_peripheral_is_connected() ? c->conn_color_connected
                                                  : c->conn_color_disconnected;
#else
    return c->conn_color_disconnected;
#endif
}

/* Several connection events come together: show only the last one. */
static void conn_work_cb(struct k_work *w) {
    ARG_UNUSED(w);
    const struct zmk_vfx_status_led_config *c = zmk_vfx_status_led_config();
    const uint32_t color = connection_color();
#if SLED_CENTRAL && IS_ENABLED(CONFIG_ZMK_BLE)
    /* Over BLE: as many blinks as the profile number, so it tells which one. */
    if (c->conn_profile_blinks && zmk_endpoint_get_selected().transport == ZMK_TRANSPORT_BLE) {
        const int n = zmk_ble_active_profile_index() + 1;
        for (int i = 0; i < n; i++) {
            put(color, 200, i + 1 < n ? 200 : CONFIG_ZMK_VFX_STATUS_LED_INTERVAL_MS);
        }
        return;
    }
#endif
    put(color, c->conn_show_ms, CONFIG_ZMK_VFX_STATUS_LED_INTERVAL_MS);
}
static K_WORK_DELAYABLE_DEFINE(conn_work, conn_work_cb);

void zmk_vfx_status_led_show_connection(void) { k_work_reschedule(&conn_work, K_MSEC(16)); }

/* ---- events ---- */

/* Critical battery: blink when reached, then again every critical_repeat_min minutes while it stays. */
static void show_critical(void) {
    const struct zmk_vfx_status_led_config *c = zmk_vfx_status_led_config();
    for (uint8_t i = 0; i < c->critical_blinks; i++) {
        put(c->battery_color_critical, c->critical_ms,
            i + 1 < c->critical_blinks ? c->critical_ms : CONFIG_ZMK_VFX_STATUS_LED_INTERVAL_MS);
    }
}

static bool critical_now;
static void critical_work_cb(struct k_work *w);
static K_WORK_DELAYABLE_DEFINE(critical_work, critical_work_cb);

static void critical_work_cb(struct k_work *w) {
    ARG_UNUSED(w);
    const uint8_t minutes = zmk_vfx_status_led_config()->critical_repeat_min;
    if (!critical_now || atomic_get(&charging) || minutes == 0) {
        return;
    }
    show_critical();
    k_work_schedule(&critical_work, K_MINUTES(minutes));
}

#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
static int on_battery(const zmk_event_t *eh) {
    const struct zmk_battery_state_changed *ev = as_zmk_battery_state_changed(eh);
    if (!started || ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    const struct zmk_vfx_status_led_config *c = zmk_vfx_status_led_config();
    if (atomic_get(&charging)) {
        critical_now = false;
        k_work_cancel_delayable(&critical_work);
        zmk_vfx_status_led_config_changed(); /* the charging color follows the level */
        return ZMK_EV_EVENT_BUBBLE;
    }
    const bool now = ev->state_of_charge > 0 && ev->state_of_charge <= c->battery_critical;
    if (now && !critical_now) {
        show_critical();
        if (c->critical_repeat_min > 0) {
            k_work_schedule(&critical_work, K_MINUTES(c->critical_repeat_min));
        }
    } else if (!now) {
        k_work_cancel_delayable(&critical_work);
    }
    critical_now = now;
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(sled_battery, on_battery);
ZMK_SUBSCRIPTION(sled_battery, zmk_battery_state_changed);
#endif

static int on_activity(const zmk_event_t *eh) {
    const struct zmk_activity_state_changed *ev = as_zmk_activity_state_changed(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    atomic_set(&asleep, ev->state == ZMK_ACTIVITY_SLEEP);
    atomic_set(&idle, ev->state != ZMK_ACTIVITY_ACTIVE);
    if (ev->state == ZMK_ACTIVITY_SLEEP) {
        K_SPINLOCK(&q_lock) { q_count = 0; }
        set_color(0); /* now, before the board powers down */
    }
    zmk_vfx_status_led_config_changed(); /* also sends the layer: none while idle */
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(sled_activity, on_activity);
ZMK_SUBSCRIPTION(sled_activity, zmk_activity_state_changed);

static int on_connection(const zmk_event_t *eh) {
    ARG_UNUSED(eh);
    if (started) {
        zmk_vfx_status_led_show_connection();
    }
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(sled_connection, on_connection);
#if SLED_CENTRAL
ZMK_SUBSCRIPTION(sled_connection, zmk_endpoint_changed);
#if IS_ENABLED(CONFIG_ZMK_BLE)
ZMK_SUBSCRIPTION(sled_connection, zmk_ble_active_profile_changed);
#endif
#elif IS_ENABLED(CONFIG_ZMK_SPLIT_BLE)
ZMK_SUBSCRIPTION(sled_connection, zmk_split_peripheral_status_changed);
#endif

static uint8_t last_layer;

/* After quick layer changes settle: flash the new layer's color, or blink its number. */
static void layer_work_cb(struct k_work *w) {
    ARG_UNUSED(w);
    const struct zmk_vfx_status_led_config *c = zmk_vfx_status_led_config();
    const uint8_t layer = layer_now();
    if (layer == SLED_NO_LAYER || layer == last_layer) {
        return; /* idle, or back from idle on the same layer */
    }
    last_layer = layer;
    if (c->layer_mode == ZMK_VFX_STATUS_LED_LAYER_FLASH) {
        put(layer_color(layer), c->layer_show_ms, CONFIG_ZMK_VFX_STATUS_LED_INTERVAL_MS / 2);
    } else if (c->layer_mode == ZMK_VFX_STATUS_LED_LAYER_NUMBER) {
        for (uint8_t i = 0; i < layer; i++) {
            put(layer_color(layer), c->layer_show_ms, c->layer_show_ms);
        }
    }
}
static K_WORK_DELAYABLE_DEFINE(layer_work, layer_work_cb);

/* The layer (or idle) changed: redraw or show it. */
static void layer_changed(void) {
    switch (zmk_vfx_status_led_config()->layer_mode) {
    case ZMK_VFX_STATUS_LED_LAYER_STEADY:
        zmk_vfx_status_led_config_changed();
        break;
    case ZMK_VFX_STATUS_LED_LAYER_FLASH:
    case ZMK_VFX_STATUS_LED_LAYER_NUMBER:
        k_work_reschedule(&layer_work, K_MSEC(100));
        break;
    default:
        break;
    }
}

#if SLED_CENTRAL
/* Send the layer to the peripheral when it changed (only what it shows: nothing while turned off). */
static uint8_t layer_sent = SLED_NO_LAYER;
static void send_layer(bool always) {
    const struct zmk_vfx_status_led_config *c = zmk_vfx_status_led_config();
    const uint8_t layer =
        c->layer_peripheral && c->layer_mode != ZMK_VFX_STATUS_LED_LAYER_OFF ? layer_now() : SLED_NO_LAYER;
    if (always || layer != layer_sent) {
        layer_sent = layer;
        sled_send_cmd(SLED_CMD_LAYER, layer);
    }
}

void sled_peripheral_connected(void) { send_layer(true); }
void sled_on_cmd(uint8_t cmd, uint8_t arg) {
    ARG_UNUSED(cmd);
    ARG_UNUSED(arg);
}

static int on_layer(const zmk_event_t *eh) {
    ARG_UNUSED(eh);
    if (started) {
        layer_changed();
        send_layer(false);
    }
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(sled_layer, on_layer);
ZMK_SUBSCRIPTION(sled_layer, zmk_layer_state_changed);
#else
void sled_peripheral_connected(void) {}
void sled_on_cmd(uint8_t cmd, uint8_t arg) {
    switch (cmd) {
    case SLED_CMD_LAYER:
        remote_layer = arg;
        if (started) {
            layer_changed();
        }
        break;
    case SLED_CMD_PREVIEW:
        zmk_vfx_status_led_preview(arg);
        break;
    default:
        break;
    }
}
#endif

/* ---- shown on request ---- */

void zmk_vfx_status_led_preview(enum zmk_vfx_status_led_preview what) {
    const struct zmk_vfx_status_led_config *c = zmk_vfx_status_led_config();
    switch (what) {
    case ZMK_VFX_STATUS_LED_PREVIEW_BATTERY:
        zmk_vfx_status_led_show_battery();
        break;
    case ZMK_VFX_STATUS_LED_PREVIEW_CONNECTION:
        zmk_vfx_status_led_show_connection();
        break;
    case ZMK_VFX_STATUS_LED_PREVIEW_CHARGING:
        put(charging_color(), c->show_ms, CONFIG_ZMK_VFX_STATUS_LED_INTERVAL_MS);
        break;
    case ZMK_VFX_STATUS_LED_PREVIEW_CRITICAL:
        show_critical();
        break;
    default:
        return;
    }
#if SLED_CENTRAL
    sled_send_cmd(SLED_CMD_PREVIEW, what);
#endif
}

/* ---- Caps Lock and Studio (central) ---- */

#if SLED_CENTRAL && IS_ENABLED(CONFIG_ZMK_HID_INDICATORS)
#include <zmk/events/hid_indicators_changed.h>
static int on_indicators(const zmk_event_t *eh) {
    const struct zmk_hid_indicators_changed *ev = as_zmk_hid_indicators_changed(eh);
    if (ev != NULL) {
        atomic_set(&caps_on, (ev->indicators & BIT(1)) != 0); /* LED usage 2: Caps Lock */
        zmk_vfx_status_led_config_changed();
    }
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(sled_indicators, on_indicators);
ZMK_SUBSCRIPTION(sled_indicators, zmk_hid_indicators_changed);
#endif

#if SLED_CENTRAL && IS_ENABLED(CONFIG_ZMK_STUDIO)
#include <zmk/studio/core.h>
static int on_studio_lock(const zmk_event_t *eh) {
    const struct zmk_studio_core_lock_state_changed *ev = as_zmk_studio_core_lock_state_changed(eh);
    if (ev != NULL) {
        atomic_set(&studio_unlocked, ev->state == ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED);
        zmk_vfx_status_led_config_changed();
    }
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(sled_studio, on_studio_lock);
ZMK_SUBSCRIPTION(sled_studio, zmk_studio_core_lock_state_changed);
#endif

/* ---- charging input ---- */

void zmk_vfx_status_led_set_charge_full(bool full) {
    if (atomic_set(&charge_full, full) != full) {
        zmk_vfx_status_led_config_changed();
    }
}

void zmk_vfx_status_led_set_charging(bool now) {
    if (atomic_set(&charging, now) != now) {
        LOG_INF("charging %s", now ? "started" : "stopped");
        zmk_vfx_status_led_config_changed();
    }
}

#if HAS_CHG
static const struct gpio_dt_spec chg = GPIO_DT_SPEC_GET(CHG_NODE, gpios);
static struct gpio_callback chg_cb;

static void chg_work_cb(struct k_work *w) {
    ARG_UNUSED(w);
    zmk_vfx_status_led_set_charging(gpio_pin_get_raw(chg.port, chg.pin) == 0);
}
static K_WORK_DELAYABLE_DEFINE(chg_work, chg_work_cb);

static void chg_isr(const struct device *port, struct gpio_callback *cb, uint32_t pins) {
    k_work_reschedule(&chg_work, K_MSEC(20)); /* debounce */
}

static void chg_init(void) {
    if (!gpio_is_ready_dt(&chg)) {
        LOG_ERR("chg_stat GPIO not ready");
        return;
    }
    /* STAT is open-drain: pull up and read the raw level. */
    int rc = gpio_pin_configure(chg.port, chg.pin, GPIO_INPUT | GPIO_PULL_UP);
    if (rc == 0) {
        rc = gpio_pin_interrupt_configure(chg.port, chg.pin, GPIO_INT_EDGE_BOTH);
    }
    if (rc == 0) {
        gpio_init_callback(&chg_cb, chg_isr, BIT(chg.pin));
        rc = gpio_add_callback(chg.port, &chg_cb);
    }
    if (rc) {
        LOG_ERR("chg_stat setup failed (%d)", rc);
        return;
    }
    k_work_schedule(&chg_work, K_MSEC(20)); /* first reading once the pull-up settled */
}
#endif

/* ---- boot: battery, then connection, then the steady color ---- */

static void boot_work_cb(struct k_work *w) {
    ARG_UNUSED(w);
#if HAS_CHG
    chg_init();
#endif
    zmk_vfx_status_led_show_battery();
    /* After the battery is known (up to a second), so they come in this order. */
    k_work_reschedule(&conn_work, K_MSEC(1100));
    started = true;
}
static K_WORK_DELAYABLE_DEFINE(boot_work, boot_work_cb);

static int status_led_init(void) {
    k_work_schedule(&boot_work, K_MSEC(200));
    return 0;
}
SYS_INIT(status_led_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
