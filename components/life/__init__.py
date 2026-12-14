"""Conway's Game of Life for the 16x16 panel (image 13).

    life:
      id: game_of_life
      time_id: ntp_time        # optional: every minute the time seeds the board
      update_interval: 150ms   # one generation per interval

The display lambda draws it into the panel's canvas:
`id(game_of_life).render(id(panel).canvas());` It pauses while it is not drawn.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import time
from esphome.const import CONF_ID, CONF_TIME_ID

DEPENDENCIES = ["display"]

life_ns = cg.esphome_ns.namespace("life")
Life = life_ns.class_("Life", cg.PollingComponent)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Life),
        cv.Optional(CONF_TIME_ID): cv.use_id(time.RealTimeClock),
    }
).extend(cv.polling_component_schema("150ms"))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    if CONF_TIME_ID in config:
        cg.add(var.set_time(await cg.get_variable(config[CONF_TIME_ID])))
