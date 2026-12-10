/*
 * &sled: a key that shows the battery or the connection on the LED (both halves), as at boot.
 *   &sled SLED_BATTERY   &sled SLED_CONNECTION   &sled SLED_BOTH
 * SPDX-License-Identifier: MIT
 */
#define DT_DRV_COMPAT zmk_behavior_vfx_status_led

#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <dt-bindings/zmk/vfx_status_led.h>

#include <zmk_vfx_status_led/status_led.h>

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
static const struct behavior_parameter_value_metadata values[] = {
    {.display_name = "Battery", .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = SLED_BATTERY},
    {.display_name = "Connection", .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = SLED_CONNECTION},
    {.display_name = "Battery and connection", .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = SLED_BOTH},
};
static const struct behavior_parameter_metadata_set set = {.param1_values = values, .param1_values_len = ARRAY_SIZE(values)};
static const struct behavior_parameter_metadata metadata = {.sets_len = 1, .sets = &set};
#endif

static int on_pressed(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    if (binding->param1 == SLED_BATTERY || binding->param1 == SLED_BOTH) {
        zmk_vfx_status_led_preview(ZMK_VFX_STATUS_LED_PREVIEW_BATTERY);
    }
    if (binding->param1 == SLED_CONNECTION || binding->param1 == SLED_BOTH) {
        zmk_vfx_status_led_preview(ZMK_VFX_STATUS_LED_PREVIEW_CONNECTION);
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .parameter_metadata = &metadata,
#endif
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &api);

#endif
