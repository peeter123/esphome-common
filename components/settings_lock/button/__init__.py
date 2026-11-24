import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import button
from esphome.const import ENTITY_CATEGORY_CONFIG

from .. import CONF_SETTINGS_LOCK_ID, SettingsLock, settings_lock_ns

DEPENDENCIES = ["settings_lock"]

SettingsLockButton = settings_lock_ns.class_("SettingsLockButton", button.Button)

CONFIG_SCHEMA = button.button_schema(
    SettingsLockButton,
    icon="mdi:lock",
    entity_category=ENTITY_CATEGORY_CONFIG,
).extend({cv.GenerateID(CONF_SETTINGS_LOCK_ID): cv.use_id(SettingsLock)})


async def to_code(config):
    var = await button.new_button(config)
    parent = await cg.get_variable(config[CONF_SETTINGS_LOCK_ID])
    cg.add(var.set_parent(parent))
