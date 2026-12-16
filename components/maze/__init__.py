"""Maze builder and solver for the 16x16 panel (image 14).

    maze:
      id: demo_maze
      mode: 5x5          # 5x5 (default) | 7x7
      flood_all: false   # true: keep flooding until all branches are explored

The display lambda draws it into the panel's canvas:
`id(demo_maze).render(id(panel).canvas());` It pauses while it is not drawn.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_MODE

DEPENDENCIES = ["display"]

CONF_FLOOD_ALL = "flood_all"

maze_ns = cg.esphome_ns.namespace("maze")
Maze = maze_ns.class_("Maze", cg.PollingComponent)
MazeMode = Maze.enum("Mode", is_class=True)

MODES = {
    "5x5": MazeMode.WIDE_5X5,
    "7x7": MazeMode.DENSE_7X7,
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Maze),
        cv.Optional(CONF_MODE, default="5x5"): cv.enum(MODES, lower=True),
        cv.Optional(CONF_FLOOD_ALL, default=False): cv.boolean,
    }
).extend(cv.polling_component_schema("60ms"))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_mode(config[CONF_MODE]))
    cg.add(var.set_flood_all(config[CONF_FLOOD_ALL]))
