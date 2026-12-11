import gzip
from pathlib import Path

import esphome.codegen as cg
from esphome.components import binary_sensor, sensor, text_sensor, uart, web_server_base
import esphome.config_validation as cv
import esphome.final_validate as fv
from esphome.const import (
    CONF_ID,
    DEVICE_CLASS_HEAT,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_PROBLEM,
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
CONF_QUIET_WHILE_BUSY = "quiet_while_busy"
CONF_DEFAULT_CUP_SIZE = "default_cup_size"
CONF_DEFAULT_STRENGTH = "default_strength"

# Buttons pressed for a default selection (see docs/protocol.md).
CUP_SIZE_BUTTONS = {"small": "FA:0F", "medium": "FA:0E", "large": "FA:0D"}
STRENGTH_BUTTONS = {"mild": "FA:10", "normal": "FA:11", "strong": "FA:12"}
CONF_WEB_PAGE = "web_page"
CONF_WEB_PAGE_DATA_ID = "web_page_data_id"
CONF_WEB_SERVER_BASE_ID = web_server_base.CONF_WEB_SERVER_BASE_ID

WEB_DIR = Path(__file__).parent / "web"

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
    "lamps": binary_sensor.binary_sensor_schema(icon="mdi:lightbulb-outline"),
}

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(JuraF90),
            cv.Optional(
                CONF_COUNTERS_UPDATE_INTERVAL, default="60s"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_QUIET_WHILE_BUSY, default=False): cv.boolean,
            cv.Optional(CONF_DEFAULT_CUP_SIZE): cv.one_of(*CUP_SIZE_BUTTONS, lower=True),
            cv.Optional(CONF_DEFAULT_STRENGTH): cv.one_of(*STRENGTH_BUTTONS, lower=True),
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
            # Serve the page in web/ at "/" of ESPHome's web_server.
            cv.Optional(CONF_WEB_PAGE, default=False): cv.boolean,
            cv.GenerateID(CONF_WEB_PAGE_DATA_ID): cv.declare_id(cg.uint8),
            cv.OnlyWith(CONF_WEB_SERVER_BASE_ID, "web_server_base"): cv.use_id(
                web_server_base.WebServerBase
            ),
            **{cv.Optional(name): schema for name, schema in COUNTERS.items()},
            **{cv.Optional(name): schema for name, schema in BINARY_SENSORS.items()},
        }
    )
    .extend(cv.polling_component_schema("10s"))
    .extend(uart.UART_DEVICE_SCHEMA)
)

_UART_FINAL_VALIDATE = uart.final_validate_device_schema(
    "jura_f90", baud_rate=9600, require_tx=True, require_rx=True
)


def _final_validate(config):
    _UART_FINAL_VALIDATE(config)
    # The page uses web_server's /events stream and REST API.
    if config[CONF_WEB_PAGE] and "web_server" not in fv.full_config.get():
        raise cv.Invalid(f"'{CONF_WEB_PAGE}: true' needs 'web_server:' in the config")
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


def _build_web_page() -> bytes:
    css = (WEB_DIR / "jura-f90.css").read_text(encoding="utf-8")
    js = (WEB_DIR / "jura-f90.js").read_text(encoding="utf-8")
    html = (
        "<!DOCTYPE html><html lang=de><head><meta charset=UTF-8>"
        '<meta name=viewport content="width=device-width,initial-scale=1">'
        "<title>Jura F90</title><link rel=icon href=data:>"
        f"<style>{css}</style></head><body><script type=module>{js}</script></body></html>"
    )
    return gzip.compress(html.encode("utf-8"), compresslevel=9, mtime=0)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)

    cg.add(var.set_counters_update_interval(config[CONF_COUNTERS_UPDATE_INTERVAL]))
    cg.add(var.set_grounds_container_capacity(config[CONF_GROUNDS_CONTAINER_CAPACITY]))
    cg.add(var.set_scroll_interval(config[CONF_SCROLL_INTERVAL]))
    cg.add(var.set_quiet_while_busy(config[CONF_QUIET_WHILE_BUSY]))
    if CONF_DEFAULT_CUP_SIZE in config:
        cg.add(var.set_default_cup_size_command(CUP_SIZE_BUTTONS[config[CONF_DEFAULT_CUP_SIZE]]))
    if CONF_DEFAULT_STRENGTH in config:
        cg.add(var.set_default_strength_command(STRENGTH_BUTTONS[config[CONF_DEFAULT_STRENGTH]]))

    if config[CONF_WEB_PAGE]:
        page = _build_web_page()
        data = cg.progmem_array(config[CONF_WEB_PAGE_DATA_ID], list(page))
        base = await cg.get_variable(config[CONF_WEB_SERVER_BASE_ID])
        cg.add(var.set_web_page(base, data, len(page)))
        cg.add_define("USE_JURA_F90_WEB_PAGE")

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
