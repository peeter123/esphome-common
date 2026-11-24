import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text
from esphome.const import ENTITY_CATEGORY_CONFIG

from .. import CONF_SETTINGS_LOCK_ID, SettingsLock, settings_lock_ns

DEPENDENCIES = ["settings_lock"]

SettingsLockText = settings_lock_ns.class_("SettingsLockText", text.Text)

# The longest entry the field accepts; a PIN is 4 digits, the rest is refused as malformed.
MAX_ENTRY_LENGTH = 8

CONFIG_SCHEMA = text.text_schema(
    SettingsLockText,
    icon="mdi:form-textbox-password",
    entity_category=ENTITY_CATEGORY_CONFIG,
    mode="PASSWORD",
).extend({cv.GenerateID(CONF_SETTINGS_LOCK_ID): cv.use_id(SettingsLock)})


async def to_code(config):
    var = await text.new_text(config, min_length=0, max_length=MAX_ENTRY_LENGTH)
    parent = await cg.get_variable(config[CONF_SETTINGS_LOCK_ID])
    cg.add(var.set_parent(parent))
