import esphome.codegen as cg
from esphome.components import output
import esphome.config_validation as cv
from esphome.const import CONF_CHANNEL, CONF_ID
from esphome.types import ConfigType

from .. import CHANNEL_SCHEMA, CONF_EMC230X_ID, emc230x_ns, final_validate_channel

DEPENDENCIES = ["emc230x"]

EMC230xOutput = emc230x_ns.class_("EMC230xOutput", output.FloatOutput)

CONFIG_SCHEMA = output.FLOAT_OUTPUT_SCHEMA.extend(CHANNEL_SCHEMA).extend(
    {cv.Required(CONF_ID): cv.declare_id(EMC230xOutput)}
)

FINAL_VALIDATE_SCHEMA = final_validate_channel


async def to_code(config: ConfigType) -> None:
    chip = await cg.get_variable(config[CONF_EMC230X_ID])
    var = cg.new_Pvariable(config[CONF_ID], chip, config[CONF_CHANNEL])
    await output.register_output(var, config)
