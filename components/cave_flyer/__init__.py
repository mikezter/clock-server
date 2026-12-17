"""Playable & self-playing Cave Flyer (Flappy Pixel) for the 16x16 panel.

    cave_flyer:
      id: demo_cave_flyer

One-button arcade flyer through a smoothly scrolling 10-bit BCM cavern with
parallax background stars. Any controller input switches to manual play;
after 5 s without input, the AI resumes seamlessly.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

cave_flyer_ns = cg.esphome_ns.namespace("cave_flyer")
CaveFlyer = cave_flyer_ns.class_("CaveFlyer", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(CaveFlyer),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
