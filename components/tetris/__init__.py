"""Playable & self-playing Tetris (all seven tetrominoes) for the 16x16 panel.

    tetris:
      id: demo_tetris
      update_interval: 90ms      # AI game tick: one move, rotation or row of fall
      ghost: true                # landing shadow preview (toggleable in UI)
      lock_bleed: false          # diffuse locked piece whiteness into the brick wall
      wipe_style: game_boy       # game_boy | nes

The game runs on its own timer while it is shown (it pauses when the display
lambda stops drawing it); the lambda draws it into the panel's canvas:
`id(demo_tetris).render(id(panel).canvas());`
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["display"]

CONF_GHOST = "ghost"
CONF_LOCK_BLEED = "lock_bleed"
CONF_WIPE_STYLE = "wipe_style"

tetris_ns = cg.esphome_ns.namespace("tetris")
Tetris = tetris_ns.class_("Tetris", cg.PollingComponent)
WipeStyle = Tetris.enum("WipeStyle", is_class=True)

WIPE_STYLES = {
    "game_boy": WipeStyle.GAME_BOY,
    "nes": WipeStyle.NES,
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Tetris),
        cv.Optional(CONF_GHOST, default=True): cv.boolean,
        cv.Optional(CONF_LOCK_BLEED, default=False): cv.boolean,
        cv.Optional(CONF_WIPE_STYLE, default="game_boy"): cv.enum(WIPE_STYLES, lower=True),
    }
).extend(cv.polling_component_schema("90ms"))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_ghost(config[CONF_GHOST]))
    cg.add(var.set_lock_bleed(config[CONF_LOCK_BLEED]))
    cg.add(var.set_wipe_style(config[CONF_WIPE_STYLE]))
