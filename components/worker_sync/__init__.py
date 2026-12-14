"""Non-blocking sync with the Cloudflare Worker (ESP8266, plain HTTP).

    worker_sync:
      id: worker
      host: clock-server.mikezter.workers.dev
      poll_interval: 2s
      max_image: 15
      animations: [8, 9, 10, 13, 14, 15]   # shown by the firmware, nothing to fetch
      disabled: [11]

Replaces http_request for the panel: requests run over ESPAsyncTCP and never
block the main loop. The display lambda reads id(worker).showing(),
image(), rows() and scene(); id(worker).dismiss() goes back to the clock.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_PORT, CONF_TIMEOUT

CONF_HOST = "host"
CONF_USER_AGENT = "user_agent"
CONF_POLL_INTERVAL = "poll_interval"
CONF_MAX_IMAGE = "max_image"
CONF_ANIMATIONS = "animations"
CONF_DISABLED = "disabled"

DEPENDENCIES = ["network"]
AUTO_LOAD = ["async_tcp"]

worker_sync_ns = cg.esphome_ns.namespace("worker_sync")
WorkerSync = worker_sync_ns.class_("WorkerSync", cg.Component)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(WorkerSync),
            cv.Required(CONF_HOST): cv.domain,
            cv.Optional(CONF_PORT, default=80): cv.port,
            cv.Optional(CONF_USER_AGENT, default="esphome"): cv.string,
            cv.Optional(CONF_POLL_INTERVAL, default="5s"): cv.positive_time_period_milliseconds,
            # Not blocking anything, so it can be generous.
            cv.Optional(CONF_TIMEOUT, default="3s"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_MAX_IMAGE, default=15): cv.int_range(min=1, max=255),
            cv.Optional(CONF_ANIMATIONS, default=[]): cv.ensure_list(cv.int_range(min=1, max=255)),
            cv.Optional(CONF_DISABLED, default=[]): cv.ensure_list(cv.int_range(min=1, max=255)),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp8266,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_host(config[CONF_HOST]))
    cg.add(var.set_port(config[CONF_PORT]))
    cg.add(var.set_user_agent(config[CONF_USER_AGENT]))
    cg.add(var.set_poll_interval(config[CONF_POLL_INTERVAL]))
    cg.add(var.set_timeout(config[CONF_TIMEOUT]))
    cg.add(var.set_max_image(config[CONF_MAX_IMAGE]))
    for a in config[CONF_ANIMATIONS]:
        cg.add(var.add_animation(a))
    for d in config[CONF_DISABLED]:
        cg.add(var.add_disabled(d))
