"""Playable & self-playing Breakout (Arkanoid) for the 16x16 panel.

    breakout:
      id: demo_breakout

Continuous 60 fps physics driven by millis() inside render(); automatically
pauses when not shown. Any controller input switches to manual play; after
5 s without input, the AI seamlessly takes over.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

breakout_ns = cg.esphome_ns.namespace("breakout")
Breakout = breakout_ns.class_("Breakout", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Breakout),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
