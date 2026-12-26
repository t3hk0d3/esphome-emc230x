import logging
import math

import esphome.codegen as cg
from esphome.components import number
import esphome.config_validation as cv
from esphome.const import (
    CONF_CHANNEL,
    CONF_INITIAL_VALUE,
    CONF_MAX_VALUE,
    CONF_MIN_VALUE,
    CONF_RESTORE_VALUE,
    CONF_STEP,
    CONF_UPDATE_INTERVAL,
    ICON_FAN,
    UNIT_REVOLUTIONS_PER_MINUTE,
)
from esphome.types import ConfigType

from .. import (
    CHANNEL_SCHEMA,
    CONF_EMC230X_ID,
    CONF_TACH_EDGES,
    CONF_TACH_MULTIPLIER,
    MAX_INTERVAL_WITH_WATCHDOG,
    config_of,
    emc230x_ns,
    final_validate_channel,
)

_LOGGER = logging.getLogger(__name__)

DEPENDENCIES = ["emc230x"]

EMC230xNumber = emc230x_ns.class_("EMC230xNumber", number.Number, cg.Component)

# As in registers.h
RPM_TIMES_COUNT = 3932160
MAX_TARGET_COUNT = 7040
MAX_TARGET_RPM = 16000

CONFIG_SCHEMA = (
    number.number_schema(EMC230xNumber, icon=ICON_FAN, unit_of_measurement=UNIT_REVOLUTIONS_PER_MINUTE)
    .extend(CHANNEL_SCHEMA)
    .extend(
        {
            # The default depends on the chip's tach settings; see final_validate()
            cv.Optional(CONF_MIN_VALUE): cv.positive_float,
            cv.Optional(CONF_MAX_VALUE, default=3000): cv.float_range(min=0, max=MAX_TARGET_RPM),
            cv.Optional(CONF_STEP, default=10): cv.float_range(min=0, min_included=False),
            cv.Optional(CONF_INITIAL_VALUE): cv.float_,
            cv.Optional(CONF_RESTORE_VALUE, default=False): cv.boolean,
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
)


def final_validate(config: ConfigType) -> ConfigType:
    final_validate_channel(config)
    chip_id = config[CONF_EMC230X_ID]
    chip = config_of(chip_id)
    edges = chip[CONF_TACH_EDGES]
    multiplier = chip[CONF_TACH_MULTIPLIER]
    lowest = math.ceil(RPM_TIMES_COUNT * multiplier * (edges - 1) / 4 / MAX_TARGET_COUNT)

    # ESPHome ignores what a final validation returns, so the default has to be filled in here.
    step = config[CONF_STEP]
    minimum = config.setdefault(CONF_MIN_VALUE, float(math.ceil(lowest / step) * step))
    maximum = config[CONF_MAX_VALUE]
    if minimum < lowest:
        raise cv.Invalid(
            f"The lowest target of {chip_id} is {lowest} RPM, with {edges} tach edges and multiplier {multiplier}",
            path=[CONF_MIN_VALUE],
        )
    if maximum <= minimum:
        raise cv.Invalid(
            f"max_value ({maximum:g} RPM) must be above min_value ({minimum:g} RPM). Set a higher max_value",
            path=[CONF_MAX_VALUE],
        )
    if CONF_INITIAL_VALUE in config and not minimum <= config[CONF_INITIAL_VALUE] <= maximum:
        raise cv.Invalid(
            f"initial_value must be from {minimum:g} to {maximum:g} RPM",
            path=[CONF_INITIAL_VALUE],
        )

    interval = chip[CONF_UPDATE_INTERVAL]
    if interval != cv.update_interval("never") and interval > MAX_INTERVAL_WITH_WATCHDOG:
        _LOGGER.warning(
            "With an update of %s only every %s, a lost tach signal is noticed late, and the chip may keep the fan slow "
            "until then. About 1s is best for target speeds",
            chip_id,
            interval,
        )
    return config


FINAL_VALIDATE_SCHEMA = final_validate


async def to_code(config: ConfigType) -> None:
    chip = await cg.get_variable(config[CONF_EMC230X_ID])
    var = await number.new_number(
        config,
        chip,
        config[CONF_CHANNEL],
        min_value=config[CONF_MIN_VALUE],
        max_value=config[CONF_MAX_VALUE],
        step=config[CONF_STEP],
    )
    await cg.register_component(var, config)
    if CONF_INITIAL_VALUE in config:
        cg.add(var.set_initial_value(config[CONF_INITIAL_VALUE]))
    if config[CONF_RESTORE_VALUE]:
        cg.add(var.set_restore_value(True))
