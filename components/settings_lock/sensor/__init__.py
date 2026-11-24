import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import sensor
from esphome.const import DEVICE_CLASS_DURATION, ENTITY_CATEGORY_DIAGNOSTIC, UNIT_SECOND

from .. import CONF_SETTINGS_LOCK_ID, SettingsLock

DEPENDENCIES = ["settings_lock"]

# No state class: Home Assistant keeps no long-term statistics for the countdown.
CONFIG_SCHEMA = sensor.sensor_schema(
    sensor.Sensor,
    unit_of_measurement=UNIT_SECOND,
    accuracy_decimals=0,
    device_class=DEVICE_CLASS_DURATION,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
).extend({cv.GenerateID(CONF_SETTINGS_LOCK_ID): cv.use_id(SettingsLock)})


async def to_code(config):
    var = await sensor.new_sensor(config)
    parent = await cg.get_variable(config[CONF_SETTINGS_LOCK_ID])
    cg.add(parent.set_seconds_left_sensor(var))
