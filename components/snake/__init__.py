"""Self-playing Snake for the 16x16 panel.

    snake:
      id: demo_snake
      update_interval: 700ms   # one move per interval

The game runs on its own timer while it is shown (it pauses when the display
lambda stops drawing it); the lambda draws it into the panel's canvas:
`id(demo_snake).render(id(panel).canvas());`
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

snake_ns = cg.esphome_ns.namespace("snake")
SnakeGame = snake_ns.class_("SnakeGame", cg.PollingComponent)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(SnakeGame),
    }
).extend(cv.polling_component_schema("700ms"))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
