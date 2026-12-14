"""Maze builder and solver for the 16x16 panel (image 14).

    maze:
      id: demo_maze
      update_interval: 60ms   # one step (carve a cell, flood, trace)

The display lambda draws it into the panel's canvas:
`id(demo_maze).render(id(panel).canvas());` It pauses while it is not drawn.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

maze_ns = cg.esphome_ns.namespace("maze")
Maze = maze_ns.class_("Maze", cg.PollingComponent)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Maze),
    }
).extend(cv.polling_component_schema("60ms"))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
