import esphome.codegen as cg
from esphome.components import fan
import esphome.config_validation as cv
from esphome.const import CONF_CHANNEL, CONF_ID, CONF_PLATFORM
import esphome.final_validate as fv
from esphome.types import ConfigType

from .. import CHANNEL_SCHEMA, CONF_EMC230X_ID, DOMAIN, emc230x_ns, final_validate_channel

DEPENDENCIES = [DOMAIN]

EMC230xFan = emc230x_ns.class_("EMC230xFan", fan.Fan, cg.Component)

CONFIG_SCHEMA = (
    fan.fan_schema(EMC230xFan, default_restore_mode="RESTORE_DEFAULT_ON")
    .extend(CHANNEL_SCHEMA)
    .extend(cv.COMPONENT_SCHEMA)
)


def final_validate(config: ConfigType) -> ConfigType:
    """Refuses a channel that something else sets as well: the fan would then show a speed that is not in effect."""
    final_validate_channel(config)
    chip_id = config[CONF_EMC230X_ID]
    for platform, name in [("fan", "another fan"), ("output", "an output"), ("number", "a number")]:
        for other in fv.full_config.get().get(platform, []):
            if (
                other.get(CONF_PLATFORM) == DOMAIN
                and other[CONF_ID].id != config[CONF_ID].id
                and other[CONF_EMC230X_ID].id == chip_id.id
                and other[CONF_CHANNEL] == config[CONF_CHANNEL]
            ):
                raise cv.Invalid(
                    f"Channel {config[CONF_CHANNEL]} of {chip_id} is already controlled by {name}",
                    path=[CONF_CHANNEL],
                )
    return config


FINAL_VALIDATE_SCHEMA = final_validate


async def to_code(config: ConfigType) -> None:
    chip = await cg.get_variable(config[CONF_EMC230X_ID])
    var = await fan.new_fan(config, chip, config[CONF_CHANNEL])
    await cg.register_component(var, config)
