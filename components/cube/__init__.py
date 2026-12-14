"""Rotating wireframe cube for the 16x16 panel (image 15).

    cube:
      id: demo_cube

Timed by millis(), not by a polling interval: the display lambda draws it
into the panel's canvas every frame: `id(demo_cube).render(id(panel).canvas());`
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

cube_ns = cg.esphome_ns.namespace("cube")
Cube = cube_ns.class_("Cube", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Cube),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
