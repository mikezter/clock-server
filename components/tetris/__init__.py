"""Self-playing Tetris (all seven tetrominoes) for the 16x16 panel.

    tetris:
      id: demo_tetris
      update_interval: 50ms   # one game tick: one move, rotation or row of fall

The game runs on its own timer while it is shown (it pauses when the display
lambda stops drawing it); the lambda draws it into the panel's canvas:
`id(demo_tetris).render(id(panel).canvas());`
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

tetris_ns = cg.esphome_ns.namespace("tetris")
Tetris = tetris_ns.class_("Tetris", cg.PollingComponent)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Tetris),
    }
).extend(cv.polling_component_schema("50ms"))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
