#include "settings_lock.h"

#include <cmath>
#include <cstdlib>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#ifdef USE_NUMBER
#include "esphome/components/number/number.h"
#endif
#ifdef USE_SELECT
#include "esphome/components/select/select.h"
#endif
#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif

namespace esphome {
namespace settings_lock {

static const char *const TAG = "settings_lock";

namespace {

// The whole text is one finite number.
bool parse_finite_float(const std::string &text, float &out) {
  if (text.empty())
    return false;
  const char *begin = text.c_str();
  char *end = nullptr;
  float value = std::strtof(begin, &end);
  if (end == begin || *end != '\0' || static_cast<size_t>(end - begin) != text.size() || !std::isfinite(value))
    return false;
  out = value;
  return true;
}

// "on", "off", "true" or "false", in any case.
bool parse_switch_value(const std::string &text, bool &out) {
  std::string lower;
  for (char c : text)
    lower += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
  if (lower == "on" || lower == "true") {
    out = true;
    return true;
  }
  if (lower == "off" || lower == "false") {
    out = false;
    return true;
  }
  return false;
}

}  // namespace

void SettingsLock::setup() {
  if (!this->enabled_) {
    this->disable_loop();
    return;
  }
  this->publish_();
}

void SettingsLock::loop() {
  this->core_.poll(millis());
  this->publish_();
}

void SettingsLock::dump_config() {
  ESP_LOGCONFIG(TAG, "Settings lock:");
  if (!this->enabled_) {
    ESP_LOGCONFIG(TAG, "  Disabled");
    return;
  }
  ESP_LOGCONFIG(TAG, "  Unlock time: %u s", static_cast<unsigned>(this->core_.unlock_ms() / 1000));
  ESP_LOGCONFIG(TAG, "  PIN held: %s", YESNO(this->core_.has_pin()));
}

// Several core calls change the state without poll() reporting it (an entry, a wrong action PIN, set_pin, the lock
// button, the gate), so the entities follow the value, published only when it differs from the last one.
void SettingsLock::publish_() {
#ifdef USE_BINARY_SENSOR
  bool unlocked = this->core_.unlocked();
  if (this->unlocked_sensor_ != nullptr && (!this->unlocked_published_ || unlocked != this->last_unlocked_)) {
    this->unlocked_sensor_->publish_state(unlocked);
    this->unlocked_published_ = true;
    this->last_unlocked_ = unlocked;
  }
#endif
#ifdef USE_SENSOR
  uint32_t seconds = this->core_.seconds_left(millis());
  if (this->seconds_left_sensor_ != nullptr && (!this->seconds_published_ || seconds != this->last_seconds_)) {
    this->seconds_left_sensor_->publish_state(static_cast<float>(seconds));
    this->seconds_published_ = true;
    this->last_seconds_ = seconds;
  }
#endif
}

bool SettingsLock::allow_write(const StringRef &name) {
  if (!this->enabled_)
    return true;
  if (this->core_.allow(millis()))
    return true;
  ESP_LOGW(TAG, "'%s' was not changed: settings are locked", name.c_str());
  std::string setting = name.str();
  for (auto *trigger : this->refused_triggers_)
    trigger->trigger(setting);
  return false;
}

bool SettingsLock::allow_write(const std::string &name) { return this->allow_write(StringRef(name)); }

bool SettingsLock::is_unlocked() {
  if (!this->enabled_)
    return false;
  this->core_.expire(millis());
  return this->core_.unlocked();
}

void SettingsLock::lock() {
  if (!this->enabled_)
    return;
  this->core_.force_lock();
}

int SettingsLock::handle_entry(const char *entry, size_t length) {
  int outcome = this->enabled_ ? this->core_.enter(entry, length, millis()) : kEntryMalformed;
  if (outcome == kEntryUnlocked) {
    ESP_LOGI(TAG, "%s", entry_text(outcome));
  } else {
    ESP_LOGW(TAG, "%s", entry_text(outcome));
  }
  return outcome;
}

// The write went through a synchronous call chain, so the gate has used the token up by now. A token that is still
// armed means the project refused the write before the gate.
int SettingsLock::finish_write_() {
  if (this->core_.token_armed()) {
    this->core_.disarm_token();
    return kActionNotGated;
  }
  return kActionOk;
}

int SettingsLock::write_setting(const std::string &pin, const std::string &entity, const std::string &value) {
  int outcome = kActionNotGated;
  if (this->enabled_) {
    outcome = this->core_.check_action_pin(pin.c_str(), pin.size(), millis());
    if (outcome == kActionOk)
      outcome = this->write_entity_(entity, value);
  }
  if (outcome == kActionOk) {
    ESP_LOGI(TAG, "settings_write: %s", action_text(outcome));
  } else {
    ESP_LOGW(TAG, "settings_write: %s", action_text(outcome));
  }
  this->last_outcome_ = outcome;
  return outcome;
}

// Looks the entity up on the root device (numbers, then switches, then selects; internal ones excluded), checks the
// value and writes once with the token armed.
int SettingsLock::write_entity_(const std::string &entity, const std::string &value) {
  uint32_t key = fnv1_hash_object_id(entity.c_str(), entity.size());
#ifdef USE_NUMBER
#ifdef USE_DEVICES
  number::Number *number = App.get_number_by_key(key, 0);
#else
  number::Number *number = App.get_number_by_key(key);
#endif
  if (number != nullptr) {
    float parsed = 0;
    if (!parse_finite_float(value, parsed) || parsed < number->traits.get_min_value() ||
        parsed > number->traits.get_max_value())
      return kActionBadValue;
    this->core_.arm_token();
    number->make_call().set_value(parsed).perform();
    return this->finish_write_();
  }
#endif
#ifdef USE_SWITCH
#ifdef USE_DEVICES
  switch_::Switch *sw = App.get_switch_by_key(key, 0);
#else
  switch_::Switch *sw = App.get_switch_by_key(key);
#endif
  if (sw != nullptr) {
    bool target = false;
    if (!parse_switch_value(value, target))
      return kActionBadValue;
    this->core_.arm_token();
    if (target) {
      sw->turn_on();
    } else {
      sw->turn_off();
    }
    return this->finish_write_();
  }
#endif
#ifdef USE_SELECT
#ifdef USE_DEVICES
  select::Select *sel = App.get_select_by_key(key, 0);
#else
  select::Select *sel = App.get_select_by_key(key);
#endif
  if (sel != nullptr) {
    if (!sel->has_option(value))
      return kActionBadValue;
    this->core_.arm_token();
    sel->make_call().set_option(value).perform();
    return this->finish_write_();
  }
#endif
  (void) key;
  return kActionNoEntity;
}

#ifdef USE_TEXT
void SettingsLockText::control(const std::string &value) {
  SettingsLock *parent = this->get_parent();
  if (parent != nullptr)
    parent->handle_entry(value.c_str(), value.size());
  // Home Assistant sends a value only when it differs from the state, so the field is set to a constant at once and
  // to the empty constant after kPinFieldClearMs. Only these two constants are ever published, never the entry.
  this->publish_state(kPinFieldBusy);
  if (parent != nullptr)
    parent->clear_pin_field_later([this]() { this->publish_state(kPinFieldIdle); });
}
#endif

#ifdef USE_BUTTON
void SettingsLockButton::press_action() {
  if (this->get_parent() != nullptr)
    this->get_parent()->lock();
}
#endif

}  // namespace settings_lock
}  // namespace esphome
