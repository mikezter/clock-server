import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import pins
from esphome.components import display, output
from esphome.const import CONF_ID, CONF_LAMBDA, CONF_NUMBER, CONF_PAGES

CONF_LATCH_PIN = "latch_pin"
CONF_CLOCK_PIN = "clock_pin"
CONF_DATA_PIN = "data_pin"
CONF_BRIGHTNESS_OUTPUT = "brightness_output"
CONF_TRANSITIONS = "transitions"
CONF_SPI = "spi"
CONF_SPI_FREQUENCY = "spi_frequency"
CONF_LOG_TIMING = "log_timing"
CONF_PWM_SYNC_PIN = "pwm_sync_pin"

# The panel writes the brightness to the PWM output itself (see
# ObegraensadPanel::set_brightness), so it needs the output headers.
AUTO_LOAD = ["output"]

obegraensad_panel_ns = cg.esphome_ns.namespace("obegraensad_panel")
ObegraensadPanel = obegraensad_panel_ns.class_(
    "ObegraensadPanel", display.DisplayBuffer
)


def _gpio_number(value):
    if isinstance(value, str) and value.upper().startswith("GPIO"):
        value = value[4:]
    return cv.int_range(min=0, max=15)(int(value))


def _validate_spi_pins(config):
    if not config[CONF_SPI]:
        return config
    clk = config[CONF_CLOCK_PIN][CONF_NUMBER]
    dat = config[CONF_DATA_PIN][CONF_NUMBER]
    lat = config[CONF_LATCH_PIN][CONF_NUMBER]
    if clk != 14 or dat != 13:
        raise cv.Invalid(
            f"ESP8266 hardware HSPI requires clock_pin: GPIO14 (D5) and data_pin: GPIO13 (D7), "
            f"got clock=GPIO{clk}, data=GPIO{dat}"
        )
    if lat in (13, 14):
        raise cv.Invalid(f"latch_pin (GPIO{lat}) collides with HSPI clock/data pins")
    return config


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
            # Use ESP8266 hardware HSPI (GPIO14 SCLK, GPIO13 MOSI) via direct
            # registers so GPIO12 (D6) stays free for latch_pin.
            cv.Optional(CONF_SPI, default=False): cv.boolean,
            cv.Optional(CONF_SPI_FREQUENCY, default="1MHz"): cv.All(
                cv.frequency, cv.Range(min=50000, max=20000000)
            ),
            # Log write_frame_() min/avg/max duration every 10 s.
            cv.Optional(CONF_LOG_TIMING, default=False): cv.boolean,
            # Optional GPIO number of the brightness PWM (EN) pin: when dimmed,
            # align HSPI shift-out into the quiet window after a PWM edge so
            # LED current transients cannot corrupt the 38 us transfer.
            cv.Optional(CONF_PWM_SYNC_PIN): _gpio_number,
        }
    ).extend(cv.polling_component_schema("200ms")),
    cv.has_at_most_one_key(CONF_PAGES, CONF_LAMBDA),
    _validate_spi_pins,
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
    cg.add(var.set_use_spi(config[CONF_SPI]))
    cg.add(var.set_spi_frequency(int(config[CONF_SPI_FREQUENCY])))
    cg.add(var.set_log_timing(config[CONF_LOG_TIMING]))
    if CONF_PWM_SYNC_PIN in config:
        cg.add(var.set_pwm_sync_pin(config[CONF_PWM_SYNC_PIN]))

    if CONF_LAMBDA in config:
        lambda_ = await cg.process_lambda(
            config[CONF_LAMBDA], [(display.DisplayRef, "it")], return_type=cg.void
        )
        cg.add(var.set_writer(lambda_))
