"""Playable & self-playing 2048 (4x4 monochrome grid) for the 16x16 panel.

    game_2048:
      id: demo_2048

Each tile occupies a 3x3 block with 1 px dark gutters and a distinct
brightness + geometric pattern for tiers 2..2048, smooth 60 fps slide/merge
animations, and a corner-heuristic attract AI that yields on DS4 input and
takes back control after 5 s idle.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

game_2048_ns = cg.esphome_ns.namespace("game_2048")
Game2048 = game_2048_ns.class_("Game2048", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Game2048),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
