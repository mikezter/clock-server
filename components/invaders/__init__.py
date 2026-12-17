"""Playable & self-playing Space Invaders for the 16x16 panel.

    invaders:
      id: demo_invaders

Marching 3x6 invader formation, destructible 2-HP shields, glowing laser
bolts, and fading explosion sparks. Any controller input switches to manual
play; after 5 s without input, the AI resumes seamlessly.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

invaders_ns = cg.esphome_ns.namespace("invaders")
SpaceInvaders = invaders_ns.class_("SpaceInvaders", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(SpaceInvaders),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
