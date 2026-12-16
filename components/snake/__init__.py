"""Self-playing Snake for the 16x16 panel.

    snake:
      id: demo_snake
      update_interval: 200ms   # one move per interval
      mode: smooth             # smooth (default) | stepped

The game runs on its own timer while it is shown (it pauses when the display
lambda stops drawing it); the lambda draws it into the panel's canvas:
`id(demo_snake).render(id(panel).canvas());`
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_MODE

DEPENDENCIES = ["display"]

MODES = ("stepped", "smooth")

snake_ns = cg.esphome_ns.namespace("snake")
SnakeGame = snake_ns.class_("SnakeGame", cg.PollingComponent)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(SnakeGame),
        cv.Optional(CONF_MODE, default="smooth"): cv.one_of(*MODES, lower=True),
    }
).extend(cv.polling_component_schema("700ms"))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_smooth(config[CONF_MODE] == "smooth"))
