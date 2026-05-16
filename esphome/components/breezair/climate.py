import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import climate, uart
from esphome.const import CONF_ID

DEPENDENCIES = ["uart"]
AUTO_LOAD = ["climate"]

breezair_ns = cg.esphome_ns.namespace("breezair")
BreezairClimate = breezair_ns.class_("BreezairClimate", climate.Climate, cg.Component)

CONF_COOLER_UART = "cooler_uart"
CONF_PANEL_UART = "panel_uart"

CONFIG_SCHEMA = climate.climate_schema(BreezairClimate).extend(
    {
        cv.Required(CONF_COOLER_UART): cv.use_id(uart.UARTComponent),
        cv.Required(CONF_PANEL_UART): cv.use_id(uart.UARTComponent),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await climate.register_climate(var, config)

    cooler = await cg.get_variable(config[CONF_COOLER_UART])
    cg.add(var.set_cooler_uart(cooler))

    panel = await cg.get_variable(config[CONF_PANEL_UART])
    cg.add(var.set_panel_uart(panel))
