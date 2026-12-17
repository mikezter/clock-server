"""Non-blocking LAN UDP game controller receiver for Tetris and Snake.

    game_input:
      id: gamepad
      port: 4210
      tetris_id: demo_tetris
      snake_id: demo_snake
      worker_id: worker

Listens on a UDP port via lwIP raw UDP (zero heap allocations per packet,
never blocks the main loop or BCM ISR) and routes controller commands from
the desktop DualShock 4 bridge (`gamepad/panel-gamepad`) to Tetris and Snake.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_PORT

DEPENDENCIES = ["network", "tetris", "snake", "worker_sync"]

CONF_TETRIS_ID = "tetris_id"
CONF_SNAKE_ID = "snake_id"
CONF_WORKER_ID = "worker_id"

game_input_ns = cg.esphome_ns.namespace("game_input")
GameInput = game_input_ns.class_("GameInput", cg.Component)

tetris_ns = cg.esphome_ns.namespace("tetris")
Tetris = tetris_ns.class_("Tetris", cg.PollingComponent)

snake_ns = cg.esphome_ns.namespace("snake")
SnakeGame = snake_ns.class_("SnakeGame", cg.PollingComponent)

worker_sync_ns = cg.esphome_ns.namespace("worker_sync")
WorkerSync = worker_sync_ns.class_("WorkerSync", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(GameInput),
        cv.Optional(CONF_PORT, default=4210): cv.port,
        cv.Required(CONF_TETRIS_ID): cv.use_id(Tetris),
        cv.Required(CONF_SNAKE_ID): cv.use_id(SnakeGame),
        cv.Required(CONF_WORKER_ID): cv.use_id(WorkerSync),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_port(config[CONF_PORT]))
    tetris = await cg.get_variable(config[CONF_TETRIS_ID])
    snake = await cg.get_variable(config[CONF_SNAKE_ID])
    worker = await cg.get_variable(config[CONF_WORKER_ID])
    cg.add(var.set_tetris(tetris))
    cg.add(var.set_snake(snake))
    cg.add(var.set_worker(worker))
