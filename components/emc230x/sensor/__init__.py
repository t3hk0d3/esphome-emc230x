import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    CONF_CHANNEL,
    CONF_TYPE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_REVOLUTIONS_PER_MINUTE,
)
from esphome.types import ConfigType

from .. import CHANNEL_SCHEMA, CONF_EMC230X_ID, EMC230xComponent, final_validate_channel

DEPENDENCIES = ["emc230x"]

TYPE_RPM = "rpm"
TYPE_FAILED_TRANSFERS = "failed_transfers"
TYPE_CHIP_RESETS = "chip_resets"

COUNTER_SCHEMA = sensor.sensor_schema(
    accuracy_decimals=0,
    state_class=STATE_CLASS_TOTAL_INCREASING,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    icon="mdi:counter",
).extend({cv.GenerateID(CONF_EMC230X_ID): cv.use_id(EMC230xComponent)})

CONFIG_SCHEMA = cv.typed_schema(
    {
        TYPE_RPM: sensor.sensor_schema(
            unit_of_measurement=UNIT_REVOLUTIONS_PER_MINUTE,
            accuracy_decimals=0,
            state_class=STATE_CLASS_MEASUREMENT,
            icon="mdi:fan",
        ).extend(CHANNEL_SCHEMA),
        TYPE_FAILED_TRANSFERS: COUNTER_SCHEMA,
        TYPE_CHIP_RESETS: COUNTER_SCHEMA,
    },
    default_type=TYPE_RPM,
)

FINAL_VALIDATE_SCHEMA = final_validate_channel


async def to_code(config: ConfigType) -> None:
    chip = await cg.get_variable(config[CONF_EMC230X_ID])
    var = await sensor.new_sensor(config)
    if config[CONF_TYPE] == TYPE_RPM:
        cg.add(chip.set_rpm_sensor(config[CONF_CHANNEL], var))
    elif config[CONF_TYPE] == TYPE_FAILED_TRANSFERS:
        cg.add(chip.set_failed_transfers_sensor(var))
    else:
        cg.add(chip.set_chip_resets_sensor(var))
