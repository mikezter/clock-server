import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import pins
from esphome.components import display, output
from esphome.const import CONF_ID, CONF_LAMBDA, CONF_PAGES

CONF_LATCH_PIN = "latch_pin"
CONF_CLOCK_PIN = "clock_pin"
CONF_DATA_PIN = "data_pin"
CONF_BRIGHTNESS_OUTPUT = "brightness_output"
CONF_TRANSITIONS = "transitions"

# The panel writes the brightness to the PWM output itself (see
# ObegraensadPanel::set_brightness), so it needs the output headers.
AUTO_LOAD = ["output"]

obegraensad_panel_ns = cg.esphome_ns.namespace("obegraensad_panel")
ObegraensadPanel = obegraensad_panel_ns.class_(
    "ObegraensadPanel", display.DisplayBuffer
)

CONFIG_SCHEMA = cv.All(
    display.FULL_DISPLAY_SCHEMA.extend(
        {
            cv.GenerateID(): cv.declare_id(ObegraensadPanel),
            cv.Required(CONF_LATCH_PIN): pins.internal_gpio_output_pin_schema,
            cv.Required(CONF_CLOCK_PIN): pins.internal_gpio_output_pin_schema,
            cv.Required(CONF_DATA_PIN): pins.internal_gpio_output_pin_schema,
            # PWM output on the panel's output-enable pin. Set the brightness
            # with id(<panel>).set_brightness(0..1); the panel writes it here,
            # dipped during a DIP transition.
            cv.Optional(CONF_BRIGHTNESS_OUTPUT): cv.use_id(output.FloatOutput),
            # Animate scene changes (see set_scene()).
            cv.Optional(CONF_TRANSITIONS, default=True): cv.boolean,
        }
    ).extend(cv.polling_component_schema("200ms")),
    cv.has_at_most_one_key(CONF_PAGES, CONF_LAMBDA),
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await display.register_display(var, config)

    cg.add(var.set_latch_pin(await cg.gpio_pin_expression(config[CONF_LATCH_PIN])))
    cg.add(var.set_clock_pin(await cg.gpio_pin_expression(config[CONF_CLOCK_PIN])))
    cg.add(var.set_data_pin(await cg.gpio_pin_expression(config[CONF_DATA_PIN])))
    if CONF_BRIGHTNESS_OUTPUT in config:
        cg.add(var.set_brightness_output(await cg.get_variable(config[CONF_BRIGHTNESS_OUTPUT])))
    cg.add(var.set_transitions(config[CONF_TRANSITIONS]))

    if CONF_LAMBDA in config:
        lambda_ = await cg.process_lambda(
            config[CONF_LAMBDA], [(display.DisplayRef, "it")], return_type=cg.void
        )
        cg.add(var.set_writer(lambda_))
