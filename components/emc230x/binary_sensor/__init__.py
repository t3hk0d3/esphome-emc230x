import esphome.codegen as cg
from esphome.components import binary_sensor
from esphome.const import CONF_CHANNEL, DEVICE_CLASS_PROBLEM
from esphome.types import ConfigType

from .. import CHANNEL_SCHEMA, CONF_EMC230X_ID, final_validate_channel

DEPENDENCIES = ["emc230x"]

CONFIG_SCHEMA = binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_PROBLEM).extend(CHANNEL_SCHEMA)

FINAL_VALIDATE_SCHEMA = final_validate_channel


async def to_code(config: ConfigType) -> None:
    chip = await cg.get_variable(config[CONF_EMC230X_ID])
    var = await binary_sensor.new_binary_sensor(config)
    cg.add(chip.set_stall_binary_sensor(config[CONF_CHANNEL], var))
