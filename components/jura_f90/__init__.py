import esphome.codegen as cg
from esphome.components import binary_sensor, sensor, text_sensor, uart
import esphome.config_validation as cv
from esphome.const import (
    CONF_ID,
    DEVICE_CLASS_HEAT,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_PROBLEM,
    DEVICE_CLASS_RUNNING,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_PERCENT,
)

CODEOWNERS = ["@f-fritz"]
DEPENDENCIES = ["uart"]
AUTO_LOAD = ["binary_sensor", "sensor", "text_sensor"]

CONF_LAST_RESPONSE = "last_response"
CONF_CUP_SIZE = "cup_size"
CONF_STRENGTH = "strength"
CONF_GROUNDS_CONTAINER_PERCENT = "grounds_container_percent"
CONF_GROUNDS_CONTAINER_CAPACITY = "grounds_container_capacity"
CONF_COUNTERS_UPDATE_INTERVAL = "counters_update_interval"
CONF_SCROLL_INTERVAL = "scroll_interval"

jura_f90_ns = cg.esphome_ns.namespace("jura_f90")
JuraF90 = jura_f90_ns.class_("JuraF90", cg.PollingComponent, uart.UARTDevice)

_LIFETIME = sensor.sensor_schema(
    icon="mdi:counter",
    accuracy_decimals=0,
    state_class=STATE_CLASS_TOTAL_INCREASING,
)

# Order must match the `Counter` enum in jura_f90.h.
COUNTERS = {
    "cups_single": _LIFETIME,
    "cups_double": _LIFETIME,
    "cups_small": _LIFETIME,
    "cups_medium": _LIFETIME,
    "cups_large": _LIFETIME,
    "descalings": _LIFETIME,
    "cups_powder": _LIFETIME,
    "rinses": _LIFETIME,
    "cleanings": _LIFETIME,
    "brews_since_cleaning": sensor.sensor_schema(
        icon="mdi:coffee-outline",
        accuracy_decimals=0,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    "grounds_container_level": sensor.sensor_schema(
        icon="mdi:trash-can-outline",
        accuracy_decimals=0,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
}

# Order must match the `Flag` enum in jura_f90.h.
BINARY_SENSORS = {
    "power": binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_POWER),
    "tray_missing": binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_PROBLEM),
    "water_low": binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_PROBLEM),
    "refill_beans": binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_PROBLEM),
    "heated_up": binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_HEAT),
    "requires_rinse_now": binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_PROBLEM),
    "requires_rinse_later": binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_PROBLEM),
    "rinsing": binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_RUNNING),
    "lamps": binary_sensor.binary_sensor_schema(icon="mdi:lightbulb-outline"),
}

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(JuraF90),
            cv.Optional(
                CONF_COUNTERS_UPDATE_INTERVAL, default="60s"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_SCROLL_INTERVAL, default="500ms"): cv.All(
                cv.positive_time_period_milliseconds,
                cv.Range(min=cv.TimePeriod(milliseconds=50)),
            ),
            cv.Optional(CONF_LAST_RESPONSE): text_sensor.text_sensor_schema(
                icon="mdi:console-line",
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            cv.Optional(CONF_CUP_SIZE): text_sensor.text_sensor_schema(icon="mdi:cup"),
            cv.Optional(CONF_STRENGTH): text_sensor.text_sensor_schema(icon="mdi:coffee"),
            cv.Optional(CONF_GROUNDS_CONTAINER_PERCENT): sensor.sensor_schema(
                icon="mdi:trash-can-outline",
                unit_of_measurement=UNIT_PERCENT,
                accuracy_decimals=0,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_GROUNDS_CONTAINER_CAPACITY, default=8): cv.int_range(
                min=1, max=255
            ),
            **{cv.Optional(name): schema for name, schema in COUNTERS.items()},
            **{cv.Optional(name): schema for name, schema in BINARY_SENSORS.items()},
        }
    )
    .extend(cv.polling_component_schema("10s"))
    .extend(uart.UART_DEVICE_SCHEMA)
)

FINAL_VALIDATE_SCHEMA = uart.final_validate_device_schema(
    "jura_f90", baud_rate=9600, require_tx=True, require_rx=True
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)

    cg.add(var.set_counters_update_interval(config[CONF_COUNTERS_UPDATE_INTERVAL]))
    cg.add(var.set_grounds_container_capacity(config[CONF_GROUNDS_CONTAINER_CAPACITY]))
    cg.add(var.set_scroll_interval(config[CONF_SCROLL_INTERVAL]))

    for index, name in enumerate(COUNTERS):
        if name in config:
            sens = await sensor.new_sensor(config[name])
            cg.add(var.set_counter_sensor(index, sens))

    for index, name in enumerate(BINARY_SENSORS):
        if name in config:
            sens = await binary_sensor.new_binary_sensor(config[name])
            cg.add(var.set_flag_sensor(index, sens))

    if CONF_GROUNDS_CONTAINER_PERCENT in config:
        sens = await sensor.new_sensor(config[CONF_GROUNDS_CONTAINER_PERCENT])
        cg.add(var.set_grounds_container_percent_sensor(sens))

    for key, setter in (
        (CONF_CUP_SIZE, var.set_cup_size_sensor),
        (CONF_STRENGTH, var.set_strength_sensor),
        (CONF_LAST_RESPONSE, var.set_last_response_sensor),
    ):
        if key in config:
            sens = await text_sensor.new_text_sensor(config[key])
            cg.add(setter(sens))
