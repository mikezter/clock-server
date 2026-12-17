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
CONF_BCM = "bcm"
CONF_OE_PIN = "oe_pin"
CONF_BCM_PRESET = "bcm_preset"
CONF_BCM_PLANES = "bcm_planes"
CONF_BCM_LSB_US = "bcm_lsb_us"
CONF_SPLIT_MSB = "split_msb"
CONF_TONE_CURVE = "tone_curve"

TONE_CURVES = {
    "linear": 0,
    "quad": 1,
    "cie1931": 2,
}

# Safe, hardware-validated BCM presets: (planes, lsb_us, recommended_update_ms).
# Dead time per plane is 68 us (30 us settle + 38 us 8 MHz HSPI shift); planes
# with 2..9 us ON-time use inline cycle-counted roll-up inside LATCH_AND_SHOW,
# allowing custom bcm_lsb_us down to 4 us (2x dimming headroom above 2 us floor).
BCM_PRESETS = {
    "4bit_30fps": (4, 320, 33),    # 16 levels,    ~197 Hz BCM, full-plane to 3.0%
    "6bit_60fps": (6, 72, 16),     # 64 levels,    ~202 Hz BCM, full-plane to 3.0%
    "7bit_60fps": (7, 36, 16),     # 128 levels,   ~198 Hz BCM, full-plane to 5.6% (6-bit @ 3%)
    "8bit_60fps": (8, 20, 16),     # 256 levels,   ~177 Hz BCM, full-plane to 10% (6-bit @ 3%)
    "9bit_60fps": (9, 8, 16),      # 512 levels,   ~213 Hz BCM, full-plane to 25% (6-bit @ 3%)
    "10bit_60fps": (10, 4, 16),    # 1024 levels,  ~210 Hz BCM, full-plane to 50% (9b @ 25%, 6b @ 3%)
}
BCM_DEAD_US = 68
BCM_MIN_LSB_US = 4
BCM_MIN_TIMER_ON_US = 10
BCM_MIN_HZ = 120.0
BCM_MIN_FPS_RATIO = 2.5
BCM_MAX_NMI_HZ = 9000.0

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


def _validate_bcm(config):
    if not config[CONF_BCM]:
        return config
    if not config[CONF_SPI]:
        raise cv.Invalid("bcm: true requires spi: true (8 MHz HSPI)")
    if CONF_OE_PIN not in config:
        raise cv.Invalid("bcm: true requires oe_pin (the panel EN / brightness GPIO)")
    if CONF_BRIGHTNESS_OUTPUT in config:
        raise cv.Invalid("bcm: true drives oe_pin directly and cannot be combined with brightness_output")
    if CONF_PWM_SYNC_PIN in config:
        raise cv.Invalid("bcm: true cannot be combined with pwm_sync_pin")

    preset_planes, preset_lsb_us, _ = BCM_PRESETS[config[CONF_BCM_PRESET]]
    planes = config.get(CONF_BCM_PLANES, preset_planes)
    lsb_us = config.get(CONF_BCM_LSB_US, preset_lsb_us)

    if lsb_us < BCM_MIN_LSB_US:
        raise cv.Invalid(
            f"bcm_lsb_us ({lsb_us} us) must be >= {BCM_MIN_LSB_US} us (inline roll-up floor)"
        )

    split_msb = config[CONF_SPLIT_MSB] and planes >= 2
    slots = planes + (1 if split_msb else 0)
    period_us = ((1 << planes) - 1) * lsb_us + slots * BCM_DEAD_US
    bcm_hz = 1_000_000.0 / period_us
    if bcm_hz < BCM_MIN_HZ:
        raise cv.Invalid(
            f"BCM refresh {bcm_hz:.1f} Hz ({planes} planes, lsb={lsb_us} us) is below "
            f"{BCM_MIN_HZ:.0f} Hz flicker floor"
        )

    # Planes/slots with peak ON-time < 10 us run inline inside LATCH_AND_SHOW (2 NMIs instead of 3).
    if split_msb:
        msb_half = lsb_us << (planes - 2)
        slot_ons = [msb_half, msb_half] + [lsb_us << (planes - 1 - p) for p in range(1, planes)]
    else:
        slot_ons = [lsb_us << (planes - 1 - p) for p in range(planes)]
    nmis_per_cycle = sum(2 if on < BCM_MIN_TIMER_ON_US else 3 for on in slot_ons)
    nmi_hz = nmis_per_cycle * bcm_hz
    if nmi_hz > BCM_MAX_NMI_HZ:
        raise cv.Invalid(
            f"BCM NMI rate {nmi_hz:.0f} IRQs/s ({slots} slots @ {bcm_hz:.1f} Hz) exceeds "
            f"{BCM_MAX_NMI_HZ:.0f} IRQs/s ESP8266 WiFi safety cap"
        )

    update_interval = config.get("update_interval")
    if update_interval is not None and hasattr(update_interval, "total_milliseconds"):
        update_ms = update_interval.total_milliseconds
        if update_ms > 0:
            fps = 1000.0 / update_ms
            if bcm_hz < BCM_MIN_FPS_RATIO * fps:
                raise cv.Invalid(
                    f"BCM refresh {bcm_hz:.1f} Hz is too close to animation FPS {fps:.1f} Hz "
                    f"(update_interval={update_ms}ms); need >= {BCM_MIN_FPS_RATIO}x ratio"
                )

    config[CONF_BCM_PLANES] = planes
    config[CONF_BCM_LSB_US] = lsb_us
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
                cv.frequency, cv.Range(min=50000, max=8000000)
            ),
            # Log write_frame_() min/avg/max duration every 10 s.
            cv.Optional(CONF_LOG_TIMING, default=False): cv.boolean,
            # Optional GPIO number of the brightness PWM (EN) pin: when dimmed,
            # align HSPI shift-out into the quiet window after a PWM edge so
            # LED current transients cannot corrupt the 38 us transfer.
            cv.Optional(CONF_PWM_SYNC_PIN): _gpio_number,
            # Hardware Timer1 Binary Code Modulation (grey levels + dimming on oe_pin).
            cv.Optional(CONF_BCM, default=False): cv.boolean,
            cv.Optional(CONF_OE_PIN): _gpio_number,
            cv.Optional(CONF_BCM_PRESET, default="10bit_60fps"): cv.one_of(
                *BCM_PRESETS.keys(), lower=True
            ),
            cv.Optional(CONF_BCM_PLANES): cv.int_range(min=1, max=10),
            cv.Optional(CONF_BCM_LSB_US): cv.int_range(min=BCM_MIN_LSB_US, max=2000),
            # Interleaved Split-MSB / MIBAM: splits plane 0 into [p0/2, p1, p0/2, p2..pN-1]
            # (halves longest glow pulse and eliminates midpoint transition flash, 0 B extra buffer RAM).
            cv.Optional(CONF_SPLIT_MSB, default=True): cv.boolean,
            # Per-pixel perceptual -> linear BCM transfer curve (linear | quad | cie1931).
            # Animations draw purely in perceptual 0..255 space; Canvas applies this curve.
            cv.Optional(CONF_TONE_CURVE, default="quad"): cv.one_of(
                *TONE_CURVES.keys(), lower=True
            ),
        }
    ).extend(cv.polling_component_schema("200ms")),
    cv.has_at_most_one_key(CONF_PAGES, CONF_LAMBDA),
    _validate_spi_pins,
    _validate_bcm,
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
    cg.add(var.set_bcm(config[CONF_BCM]))
    if CONF_OE_PIN in config:
        cg.add(var.set_oe_pin(config[CONF_OE_PIN]))
    if config[CONF_BCM]:
        cg.add_define("OBEGRAENSAD_BCM_PLANES", config[CONF_BCM_PLANES])
        cg.add(var.set_bcm_lsb_us(config[CONF_BCM_LSB_US]))
        cg.add(var.set_split_msb(config[CONF_SPLIT_MSB]))
    cg.add_define("OBEGRAENSAD_TONE_CURVE", TONE_CURVES[config[CONF_TONE_CURVE]])

    if CONF_LAMBDA in config:
        lambda_ = await cg.process_lambda(
            config[CONF_LAMBDA], [(display.DisplayRef, "it")], return_type=cg.void
        )
        cg.add(var.set_writer(lambda_))
