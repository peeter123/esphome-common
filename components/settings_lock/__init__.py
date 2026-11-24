"""Shared settings PIN lock: the component and its platforms (text, button, binary_sensor, sensor)."""
import re

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import automation
from esphome.const import CONF_ID, CONF_PIN, CONF_TRIGGER_ID

CODEOWNERS = []

CONF_ENABLED = "enabled"
CONF_SETTINGS_LOCK_ID = "settings_lock_id"
CONF_UNLOCK_DURATION = "unlock_duration"
CONF_ON_WRITE_REFUSED = "on_write_refused"

UNLOCK_MIN_MS = 10 * 1000
UNLOCK_MAX_MS = 24 * 60 * 60 * 1000
DEFAULT_UNLOCK = "5min"

settings_lock_ns = cg.esphome_ns.namespace("settings_lock")
SettingsLock = settings_lock_ns.class_("SettingsLock", cg.Component)
WriteRefusedTrigger = automation.Trigger.template(cg.std_string)

_PIN_PATTERN = re.compile(r"[0-9]{4}")


def pin_string(value):
    """Exactly 4 ASCII decimal digits, given as a string (an unquoted 0123 is a YAML number)."""
    if not isinstance(value, str):
        raise cv.Invalid('the PIN must be a quoted string of exactly 4 digits, such as "0123"')
    if _PIN_PATTERN.fullmatch(value) is None:
        raise cv.Invalid("the PIN must be exactly 4 digits")
    return str(value)


def unlock_duration(value):
    value = cv.positive_time_period_milliseconds(value)
    if not UNLOCK_MIN_MS <= value.total_milliseconds <= UNLOCK_MAX_MS:
        raise cv.Invalid("unlock_duration must be between 10s and 24h")
    return value


def _check_pin_when_enabled(config):
    # A disabled lock needs no PIN and ignores one, so a malformed value passes there.
    if config[CONF_ENABLED] and CONF_PIN in config:
        with cv.prepend_path(CONF_PIN):
            config[CONF_PIN] = pin_string(config[CONF_PIN])
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(SettingsLock),
            cv.Optional(CONF_ENABLED, default=True): cv.boolean,
            cv.Optional(CONF_PIN): cv.valid,
            cv.Optional(CONF_UNLOCK_DURATION, default=DEFAULT_UNLOCK): unlock_duration,
            cv.Optional(CONF_ON_WRITE_REFUSED): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(WriteRefusedTrigger)}
            ),
        }
    ),
    _check_pin_when_enabled,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID], config[CONF_UNLOCK_DURATION].total_milliseconds)
    await cg.register_component(var, config)
    cg.add(var.set_enabled(config[CONF_ENABLED]))
    if not config[CONF_ENABLED]:
        return
    if CONF_PIN in config:
        cg.add(var.set_pin(config[CONF_PIN]))
    for conf in config.get(CONF_ON_WRITE_REFUSED, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID])
        cg.add(var.add_on_write_refused_trigger(trigger))
        await automation.build_automation(trigger, [(cg.std_string, "setting")], conf)
