"""Microchip EMC230x I2C fan controllers."""

from dataclasses import dataclass
import logging

import esphome.codegen as cg
from esphome.cpp_generator import MockObj
from esphome.components import i2c
import esphome.config_validation as cv
from esphome.const import (
    CONF_ADDRESS,
    CONF_CHANNEL,
    CONF_CHANNELS,
    CONF_I2C_ID,
    CONF_ID,
    CONF_MODEL,
    CONF_SCAN,
    CONF_UPDATE_INTERVAL,
)
from esphome.core import CORE, HexInt, TimePeriodMilliseconds
import esphome.final_validate as fv
from esphome.types import ConfigType

_LOGGER = logging.getLogger(__name__)

DOMAIN = "emc230x"
DEPENDENCIES = ["i2c"]
MULTI_CONF = True

CONF_EMC230X_ID = "emc230x_id"
CONF_WATCHDOG = "watchdog"
CONF_PWM_FREQUENCY = "pwm_frequency"
CONF_TACH_EDGES = "tach_edges"
CONF_TACH_MULTIPLIER = "tach_multiplier"
CONF_RAMP_TIME = "ramp_time"
CONF_STAGGER_TIME = "stagger_time"
CONF_NOISE_FILTER = "noise_filter"
CONF_FAN_ALERTS = "fan_alerts"
CONF_MIN_DRIVE = "min_drive"

emc230x_ns = cg.esphome_ns.namespace("emc230x")
EMC230xComponent = emc230x_ns.class_("EMC230xComponent", cg.PollingComponent, i2c.I2CDevice)
Settings = emc230x_ns.struct("Settings")
PwmFrequency = emc230x_ns.enum("PwmFrequency", is_class=True)

Model = emc230x_ns.enum("Model", is_class=True)

# In the order of POSSIBLE_ADDRESSES in registers.h: bit n of a mask of addresses is the address with index n here.
POSSIBLE_ADDRESSES = (0x2C, 0x2D, 0x2E, 0x2F, 0x4C, 0x4D)


@dataclass(frozen=True)
class ModelInfo:
    """What the YAML can check. The driver has its own copy in registers.cpp."""

    code: MockObj
    channel_count: int
    addresses: tuple[int, ...]


MODEL_AUTO = "AUTO"

MODELS = {
    "EMC2301": ModelInfo(Model.EMC2301, 1, (0x2F,)),
    "EMC2302": ModelInfo(Model.EMC2302, 2, (0x2E, 0x2F)),
    "EMC2303": ModelInfo(Model.EMC2303, 3, POSSIBLE_ADDRESSES),
    "EMC2305": ModelInfo(Model.EMC2305, 5, POSSIBLE_ADDRESSES),
    MODEL_AUTO: ModelInfo(Model.AUTO, 5, ()),
}

# In Hz, as written in the YAML; the names carry the data sheet's exact values (table 4-2).
PWM_FREQUENCIES = {
    26000: PwmFrequency.HZ_26000,
    19500: PwmFrequency.HZ_19531,
    4900: PwmFrequency.HZ_4882,
    2400: PwmFrequency.HZ_2441,
}

# The chip's watchdog expires after 4 s; this leaves room for a late update.
MAX_INTERVAL_WITH_WATCHDOG = TimePeriodMilliseconds(seconds=3)

validate_channel = cv.int_range(min=1, max=5)


def validate_channels(value) -> list[int]:
    channels = cv.All(cv.ensure_list(validate_channel), cv.Length(min=1))(value)
    for channel in channels:
        if channels.count(channel) > 1:
            raise cv.Invalid(f"Channel {channel} is listed more than once")
    return sorted(channels)


def validate_pwm_frequency(value) -> int:
    frequency = round(cv.frequency(value))
    if frequency not in PWM_FREQUENCIES:
        raise cv.Invalid("The PWM frequency must be 26kHz, 19.5kHz, 4.9kHz or 2.4kHz")
    return frequency


def validate_ramp_time(value) -> TimePeriodMilliseconds:
    ramp_time = cv.positive_time_period_milliseconds(value)
    if ramp_time.total_milliseconds != 0 and not 500 <= ramp_time.total_milliseconds <= 25500:
        raise cv.Invalid("The ramp time must be 0s, or 0.5s to 25.5s")
    return ramp_time


def validate_stagger_time(value) -> TimePeriodMilliseconds:
    stagger_time = cv.positive_time_period_milliseconds(value)
    if stagger_time.total_milliseconds != 0 and not 100 <= stagger_time.total_milliseconds <= 5000:
        raise cv.Invalid("The stagger time must be 0s, or 0.1s to 5s")
    return stagger_time


def validate_stagger_watchdog(config: ConfigType) -> ConfigType:
    if CONF_STAGGER_TIME not in config:
        return {**config, CONF_STAGGER_TIME: TimePeriodMilliseconds(seconds=1)}
    if config[CONF_STAGGER_TIME].total_milliseconds != 0 and not config[CONF_WATCHDOG]:
        raise cv.Invalid(
            "stagger_time needs the watchdog. Without it, fans that are still waiting would never start if the updates "
            "stopped. Remove stagger_time, or set 'watchdog: true'",
            path=[CONF_STAGGER_TIME],
        )
    return config


def validate_min_drive(value) -> float:
    min_drive = cv.unbounded_possibly_negative_percentage(value)
    if not 0.1 <= min_drive <= 1.0:
        raise cv.Invalid("The minimum drive must be 10% to 100%")
    return min_drive


def validate_interval(config: ConfigType) -> ConfigType:
    interval = config[CONF_UPDATE_INTERVAL]
    # "never" is the largest interval there is, but then someone else runs the updates.
    if config[CONF_WATCHDOG] and interval != cv.update_interval("never") and interval > MAX_INTERVAL_WITH_WATCHDOG:
        raise cv.Invalid(
            "With an interval above 3s the watchdog would expire between updates. Use a shorter interval, "
            "'never' to run the updates yourself, or 'watchdog: false'",
            path=[CONF_UPDATE_INTERVAL],
        )
    return config


def validate_model_address(config: ConfigType) -> ConfigType:
    model = config[CONF_MODEL]
    possible = MODELS[model].addresses
    if model == MODEL_AUTO:
        if CONF_ADDRESS in config:
            raise cv.Invalid(
                "'model: auto' finds the address by itself. Remove 'address', or name the model", path=[CONF_ADDRESS]
            )
        return config
    names = ", ".join(f"0x{address:02X}" for address in possible)
    if CONF_ADDRESS not in config:
        if len(possible) > 1:
            raise cv.Invalid(f"'address' is a required option. An {model} has one of these: {names}")
        return {**config, CONF_ADDRESS: possible[0]}
    if config[CONF_ADDRESS] not in possible:
        raise cv.Invalid(
            f"An {model} cannot have the address 0x{config[CONF_ADDRESS]:02X}, only {names}", path=[CONF_ADDRESS]
        )
    return config


def validate_model_channels(config: ConfigType) -> ConfigType:
    count = MODELS[config[CONF_MODEL]].channel_count
    for channel in config.get(CONF_CHANNELS, []):
        if channel > count:
            raise cv.Invalid(
                f"Channel {channel} does not exist: an {config[CONF_MODEL]} has {count} fan{'s' if count > 1 else ''}",
                path=[CONF_CHANNELS],
            )
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(EMC230xComponent),
            cv.Required(CONF_MODEL): cv.one_of(*MODELS, upper=True),
            # All that the model has by default, see channels_of().
            cv.Optional(CONF_CHANNELS): validate_channels,
            # Depends on the model, see validate_model_address().
            cv.Optional(CONF_ADDRESS): cv.i2c_address,
            cv.GenerateID(CONF_I2C_ID): cv.use_id(i2c.I2CBus),
            cv.Optional(CONF_WATCHDOG, default=True): cv.boolean,
            cv.Optional(CONF_PWM_FREQUENCY, default="26kHz"): validate_pwm_frequency,
            cv.Optional(CONF_TACH_EDGES, default=5): cv.one_of(3, 5, 7, 9, int=True),
            cv.Optional(CONF_TACH_MULTIPLIER, default=1): cv.one_of(1, 2, 4, 8, int=True),
            cv.Optional(CONF_RAMP_TIME, default="0s"): validate_ramp_time,
            # 1s by default, filled in below: only a time that somebody has set is refused without the watchdog.
            cv.Optional(CONF_STAGGER_TIME): validate_stagger_time,
            cv.Optional(CONF_NOISE_FILTER, default=True): cv.boolean,
            cv.Optional(CONF_FAN_ALERTS, default=False): cv.boolean,
            cv.Optional(CONF_MIN_DRIVE, default="20%"): validate_min_drive,
        }
    )
    # No default interval on purpose: with a timer, the chip's watchdog is fed even when the code that sets the speeds
    # has stopped. Whoever relies on it must say "never", and must not lose that by forgetting a line.
    .extend(cv.polling_component_schema(None)),
    validate_model_address,
    validate_model_channels,
    validate_interval,
    validate_stagger_watchdog,
)


def channels_of(config: ConfigType) -> list[int]:
    return config.get(CONF_CHANNELS, list(range(1, MODELS[config[CONF_MODEL]].channel_count + 1)))


def heard_buses(bus_id, full_config) -> set[str]:
    """The bus itself and, behind a multiplexer, those in front of it: a transfer reaches the devices on all of them."""
    buses = {bus_id.id}
    path = full_config.get_path_for_id(bus_id)[:-1]
    while path:
        parent = full_config.get_config_for_path(path)
        if isinstance(parent, dict) and CONF_I2C_ID in parent:
            return buses | heard_buses(parent[CONF_I2C_ID], full_config)
        path = path[:-1]
    return buses


def others_on_the_bus(config: ConfigType, full_config) -> list[ConfigType]:
    buses = heard_buses(config[CONF_I2C_ID], full_config)
    return [
        other
        for other in full_config[DOMAIN]
        if other[CONF_ID].id != config[CONF_ID].id and other[CONF_I2C_ID].id in buses
    ]


def config_of(component_id) -> ConfigType:
    full_config = fv.full_config.get()
    return full_config.get_config_for_path(full_config.get_path_for_id(component_id)[:-1])


def final_validate_bus(config: ConfigType) -> ConfigType:
    if config_of(config[CONF_I2C_ID]).get(CONF_SCAN):
        _LOGGER.warning(
            "The I2C bus of %s is scanned at every start. That restarts the chip's watchdog before the fans are in a "
            "safe state. Set 'scan: false'",
            config[CONF_ID],
        )
    return config


def final_validate_others(config: ConfigType) -> ConfigType:
    """Refuses two entries for what may be one chip: each would undo what the other one sets."""
    for other in others_on_the_bus(config, fv.full_config.get()):
        if config[CONF_MODEL] == MODEL_AUTO:
            raise cv.Invalid(
                f"'model: auto' is for a single chip on the bus, but {other[CONF_ID]} is on it too. Name the model and "
                "the address of each",
                path=[CONF_MODEL],
            )
        if other.get(CONF_ADDRESS) == config[CONF_ADDRESS]:
            first, second = sorted([config[CONF_ID].id, other[CONF_ID].id])
            raise cv.Invalid(
                f"{first} and {second} have the same address 0x{config[CONF_ADDRESS]:02X} on the same I2C bus",
                path=[CONF_ADDRESS],
            )
    return config


FINAL_VALIDATE_SCHEMA = cv.All(final_validate_bus, final_validate_others)

# For the platforms
CHANNEL_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_EMC230X_ID): cv.use_id(EMC230xComponent),
        cv.Required(CONF_CHANNEL): validate_channel,
    }
)


def final_validate_channel(config: ConfigType) -> ConfigType:
    """Refuses a channel that is not in the chip's `channels`, because nothing would ever read or write it."""
    if CONF_CHANNEL not in config:
        return config
    chip_id = config[CONF_EMC230X_ID]
    if config[CONF_CHANNEL] not in channels_of(config_of(chip_id)):
        raise cv.Invalid(
            f"Channel {config[CONF_CHANNEL]} is not in the channels list of {chip_id}",
            path=[CONF_CHANNEL],
        )
    return config


async def to_code(config: ConfigType) -> None:
    others = [other[CONF_ADDRESS] for other in others_on_the_bus(config, CORE.config)]
    settings = cg.StructInitializer(
        Settings,
        ("model", MODELS[config[CONF_MODEL]].code),
        ("address", HexInt(config.get(CONF_ADDRESS, 0))),
        ("other_addresses", HexInt(sum(1 << POSSIBLE_ADDRESSES.index(address) for address in others))),
        ("channels_in_use", HexInt(sum(1 << (channel - 1) for channel in channels_of(config)))),
        ("channels_listed", CONF_CHANNELS in config),
        ("watchdog", config[CONF_WATCHDOG]),
        ("pwm_frequency", PWM_FREQUENCIES[config[CONF_PWM_FREQUENCY]]),
        ("tach_edges", config[CONF_TACH_EDGES]),
        ("tach_multiplier", config[CONF_TACH_MULTIPLIER]),
        ("ramp_time_ms", config[CONF_RAMP_TIME].total_milliseconds),
        ("stagger_time_ms", config[CONF_STAGGER_TIME].total_milliseconds),
        ("noise_filter", config[CONF_NOISE_FILTER]),
        ("fan_alerts", config[CONF_FAN_ALERTS]),
        ("min_drive", round(config[CONF_MIN_DRIVE] * 255)),
    )
    var = cg.new_Pvariable(config[CONF_ID], settings)
    await cg.register_component(var, config)
    # The driver has the address, because with "auto" it is not known yet.
    cg.add(var.set_i2c_bus(await cg.get_variable(config[CONF_I2C_ID])))
