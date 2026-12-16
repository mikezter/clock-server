"""Maze builder and solver for the 16x16 panel (image 14).

    maze:
      id: demo_maze
      mode: 8x8           # 5x5 | 7x7 | 8x8 (default)
      wide_7x7: random    # none | centered | random (7x7: widen 1 row+col to fill 16x16)
      flood_all: true     # true (default): flood all branches; false: stop at exit

The display lambda draws it into the panel's canvas:
`id(demo_maze).render(id(panel).canvas());` It pauses while it is not drawn.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_MODE

DEPENDENCIES = ["display"]

CONF_WIDE_7X7 = "wide_7x7"
CONF_FLOOD_ALL = "flood_all"

maze_ns = cg.esphome_ns.namespace("maze")
Maze = maze_ns.class_("Maze", cg.PollingComponent)
MazeMode = Maze.enum("Mode", is_class=True)
Wide7x7 = Maze.enum("Wide7x7", is_class=True)

MODES = {
    "5x5": MazeMode.WIDE_5X5,
    "7x7": MazeMode.DENSE_7X7,
    "8x8": MazeMode.DENSE_8X8,
}

WIDE_7X7_OPTIONS = {
    "none": Wide7x7.NONE,
    "centered": Wide7x7.CENTERED,
    "random": Wide7x7.RANDOM,
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Maze),
        cv.Optional(CONF_MODE, default="8x8"): cv.enum(MODES, lower=True),
        cv.Optional(CONF_WIDE_7X7, default="random"): cv.enum(WIDE_7X7_OPTIONS, lower=True),
        cv.Optional(CONF_FLOOD_ALL, default=True): cv.boolean,
    }
).extend(cv.polling_component_schema("60ms"))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_mode(config[CONF_MODE]))
    cg.add(var.set_wide_7x7(config[CONF_WIDE_7X7]))
    cg.add(var.set_flood_all(config[CONF_FLOOD_ALL]))
