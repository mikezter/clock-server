"""Organic morphing metaball ("lava") animation for the 16x16 panel (image 17).

    lava:
      id: demo_lava

Timed by millis(), not by a polling interval: the display lambda draws it
into the panel's canvas every frame: `id(demo_lava).render(id(panel).canvas());`
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

lava_ns = cg.esphome_ns.namespace("lava")
Lava = lava_ns.class_("Lava", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Lava),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
