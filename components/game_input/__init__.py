"""Non-blocking LAN UDP game controller receiver for all 7 playable games.

    game_input:
      id: gamepad
      port: 4210
      tetris_id: demo_tetris
      snake_id: demo_snake
      breakout_id: demo_breakout
      pong_id: demo_pong
      cave_flyer_id: demo_cave_flyer
      invaders_id: demo_invaders
      game_2048_id: demo_2048
      worker_id: worker

Listens on a UDP port via lwIP raw UDP (zero heap allocations per packet,
never blocks the main loop or BCM ISR) and routes controller commands from
the desktop DualShock 4 bridge (`gamepad/panel-gamepad`) to the active game.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_PORT

DEPENDENCIES = ["network", "tetris", "snake", "worker_sync"]

CONF_TETRIS_ID = "tetris_id"
CONF_SNAKE_ID = "snake_id"
CONF_BREAKOUT_ID = "breakout_id"
CONF_PONG_ID = "pong_id"
CONF_CAVE_FLYER_ID = "cave_flyer_id"
CONF_INVADERS_ID = "invaders_id"
CONF_GAME_2048_ID = "game_2048_id"
CONF_WORKER_ID = "worker_id"

game_input_ns = cg.esphome_ns.namespace("game_input")
GameInput = game_input_ns.class_("GameInput", cg.Component)

Tetris = cg.esphome_ns.namespace("tetris").class_("Tetris", cg.PollingComponent)
SnakeGame = cg.esphome_ns.namespace("snake").class_("SnakeGame", cg.PollingComponent)
Breakout = cg.esphome_ns.namespace("breakout").class_("Breakout", cg.Component)
Pong = cg.esphome_ns.namespace("pong").class_("Pong", cg.Component)
CaveFlyer = cg.esphome_ns.namespace("cave_flyer").class_("CaveFlyer", cg.Component)
SpaceInvaders = cg.esphome_ns.namespace("invaders").class_("SpaceInvaders", cg.Component)
Game2048 = cg.esphome_ns.namespace("game_2048").class_("Game2048", cg.Component)
WorkerSync = cg.esphome_ns.namespace("worker_sync").class_("WorkerSync", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(GameInput),
        cv.Optional(CONF_PORT, default=4210): cv.port,
        cv.Required(CONF_TETRIS_ID): cv.use_id(Tetris),
        cv.Required(CONF_SNAKE_ID): cv.use_id(SnakeGame),
        cv.Optional(CONF_BREAKOUT_ID): cv.use_id(Breakout),
        cv.Optional(CONF_PONG_ID): cv.use_id(Pong),
        cv.Optional(CONF_CAVE_FLYER_ID): cv.use_id(CaveFlyer),
        cv.Optional(CONF_INVADERS_ID): cv.use_id(SpaceInvaders),
        cv.Optional(CONF_GAME_2048_ID): cv.use_id(Game2048),
        cv.Required(CONF_WORKER_ID): cv.use_id(WorkerSync),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_port(config[CONF_PORT]))
    cg.add(var.set_tetris(await cg.get_variable(config[CONF_TETRIS_ID])))
    cg.add(var.set_snake(await cg.get_variable(config[CONF_SNAKE_ID])))
    if CONF_BREAKOUT_ID in config:
        cg.add(var.set_breakout(await cg.get_variable(config[CONF_BREAKOUT_ID])))
    if CONF_PONG_ID in config:
        cg.add(var.set_pong(await cg.get_variable(config[CONF_PONG_ID])))
    if CONF_CAVE_FLYER_ID in config:
        cg.add(var.set_cave_flyer(await cg.get_variable(config[CONF_CAVE_FLYER_ID])))
    if CONF_INVADERS_ID in config:
        cg.add(var.set_invaders(await cg.get_variable(config[CONF_INVADERS_ID])))
    if CONF_GAME_2048_ID in config:
        cg.add(var.set_game_2048(await cg.get_variable(config[CONF_GAME_2048_ID])))
    cg.add(var.set_worker(await cg.get_variable(config[CONF_WORKER_ID])))
