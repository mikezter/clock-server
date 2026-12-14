import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import time
from esphome.const import CONF_ID, CONF_TIME_ID

# Matrix code rain for a 16x16 binary display. Not a display itself: the
# display lambda calls id(<id>).render(id(panel).canvas()) once per frame
# while it is shown.
DEPENDENCIES = ["display"]

matrix_rain_ns = cg.esphome_ns.namespace("matrix_rain")
MatrixRain = matrix_rain_ns.class_("MatrixRain", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(MatrixRain),
        # Optional: every 30 s the current time crystallises out of the rain.
        cv.Optional(CONF_TIME_ID): cv.use_id(time.RealTimeClock),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    if CONF_TIME_ID in config:
        cg.add(var.set_time(await cg.get_variable(config[CONF_TIME_ID])))
