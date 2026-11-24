import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor
from esphome.const import DEVICE_CLASS_LOCK, ENTITY_CATEGORY_DIAGNOSTIC

from .. import CONF_SETTINGS_LOCK_ID, SettingsLock

DEPENDENCIES = ["settings_lock"]

CONFIG_SCHEMA = binary_sensor.binary_sensor_schema(
    binary_sensor.BinarySensor,
    device_class=DEVICE_CLASS_LOCK,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
).extend({cv.GenerateID(CONF_SETTINGS_LOCK_ID): cv.use_id(SettingsLock)})


async def to_code(config):
    var = await binary_sensor.new_binary_sensor(config)
    parent = await cg.get_variable(config[CONF_SETTINGS_LOCK_ID])
    cg.add(parent.set_unlocked_binary_sensor(var))
