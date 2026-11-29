import esphome.codegen as cg
from esphome.components import sensor, text_sensor, uart
import esphome.config_validation as cv
from esphome.const import CONF_ID, STATE_CLASS_TOTAL_INCREASING

CODEOWNERS = ["@f-fritz"]
DEPENDENCIES = ["uart"]
AUTO_LOAD = ["sensor", "text_sensor"]

CONF_LAST_RESPONSE = "last_response"

jura_f90_ns = cg.esphome_ns.namespace("jura_f90")
JuraF90 = jura_f90_ns.class_("JuraF90", cg.PollingComponent, uart.UARTDevice)

# Order must match the `Counter` enum in jura_f90.h.
COUNTERS = [
    "cups_single",
    "cups_double",
    "cups_small",
    "cups_medium",
    "cups_large",
    "descalings",
    "cups_powder",
    "rinses",
    "cleanings",
]

COUNTER_SCHEMA = sensor.sensor_schema(
    icon="mdi:counter",
    accuracy_decimals=0,
    state_class=STATE_CLASS_TOTAL_INCREASING,
)

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(JuraF90),
            cv.Optional(CONF_LAST_RESPONSE): text_sensor.text_sensor_schema(
                icon="mdi:console-line"
            ),
            **{cv.Optional(name): COUNTER_SCHEMA for name in COUNTERS},
        }
    )
    .extend(cv.polling_component_schema("300s"))
    .extend(uart.UART_DEVICE_SCHEMA)
)

FINAL_VALIDATE_SCHEMA = uart.final_validate_device_schema(
    "jura_f90", baud_rate=9600, require_tx=True, require_rx=True
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)

    for index, name in enumerate(COUNTERS):
        if name in config:
            sens = await sensor.new_sensor(config[name])
            cg.add(var.set_counter_sensor(index, sens))

    if CONF_LAST_RESPONSE in config:
        sens = await text_sensor.new_text_sensor(config[CONF_LAST_RESPONSE])
        cg.add(var.set_last_response_sensor(sens))
