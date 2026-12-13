"""Self-playing falling-blocks game (the seven tetrominoes) for the 16x16 panel.

    falling_blocks:
      id: blocks
      update_interval: 50ms   # one game tick: one move, rotation or row of fall

The game runs on its own timer; the display lambda only draws it:
`id(blocks).draw(it);`
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

falling_blocks_ns = cg.esphome_ns.namespace("falling_blocks")
FallingBlocks = falling_blocks_ns.class_("FallingBlocks", cg.PollingComponent)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(FallingBlocks),
    }
).extend(cv.polling_component_schema("50ms"))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
