"""Playable 1P/2P & self-playing Pong for the 16x16 panel.

    pong:
      id: demo_pong

Left Stick / D-pad controls Player 1 (left paddle); Right Stick controls
Player 2 (right paddle) for instant 2-player couch Pong on a single DS4.
Each paddle reverts independently to AI after 5 s without input.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

pong_ns = cg.esphome_ns.namespace("pong")
Pong = pong_ns.class_("Pong", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Pong),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
