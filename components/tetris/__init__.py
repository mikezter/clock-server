"""Self-playing Tetris (all seven tetrominoes) for the 16x16 panel.

    tetris:
      id: demo_tetris
      update_interval: 50ms   # one game tick: one move, rotation or row of fall

The game runs on its own timer; the display lambda only draws it:
`id(demo_tetris).draw(it);`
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
