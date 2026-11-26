#pragma once
// The shared settings PIN lock as an ESPHome component. The state machine is settings_lock_core.h; this class
// owns the clock, the logging, the entities' publishing and the lookup for the generic write action. Nothing here is
// specific to a platform, so it also builds for the host platform.
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/helpers.h"
#include "esphome/core/string_ref.h"
#include "settings_lock_core.h"

#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_BUTTON
#include "esphome/components/button/button.h"
#endif
#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_TEXT
#include "esphome/components/text/text.h"
#endif

namespace esphome {
namespace settings_lock {

class SettingsLock : public Component {
 public:
  explicit SettingsLock(uint32_t unlock_ms) : core_(unlock_ms) {}

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_enabled(bool enabled) { this->enabled_ = enabled; }
  bool is_enabled() const { return this->enabled_; }

  /// Hands over the PIN at run time (a NUL-terminated string of exactly 4 digits). The PIN already held changes
  /// nothing, so an open window stays open; a different PIN replaces it and locks, a malformed one or nullptr clears
  /// it and locks.
  void set_pin(const char *pin) { this->core_.set_pin(pin); }

#ifdef USE_BINARY_SENSOR
  void set_unlocked_binary_sensor(binary_sensor::BinarySensor *sensor) { this->unlocked_sensor_ = sensor; }
#endif
#ifdef USE_SENSOR
  void set_seconds_left_sensor(sensor::Sensor *sensor) { this->seconds_left_sensor_ = sensor; }
#endif
  void add_on_write_refused_trigger(Trigger<std::string> *trigger) { this->refused_triggers_.push_back(trigger); }

  /// The gate of a guarded write, called after the project's own checks. True when the write may go ahead: the lock
  /// is disabled, the action's token allows it, or the settings are unlocked (which restarts the window). Otherwise a
  /// warning names the setting, on_write_refused fires and the result is false.
  bool allow_write(const StringRef &name);
  bool allow_write(const std::string &name);

  /// The settings_write action: decides in the spec's order and returns a kAction* outcome (0 = written).
  int write_setting(const std::string &pin, const std::string &entity, const std::string &value);
  /// The outcome of the latest write_setting() call, for the action's response (0 = written).
  int last_outcome() const { return this->last_outcome_; }
  /// The outcome's text for a response or a log line. It never contains a PIN.
  const char *outcome_text(int outcome) const { return action_text(outcome); }

  /// True while the unlock window is open; always false while the lock is disabled (allow_write passes then).
  /// Runs the expiry first.
  bool is_unlocked();
  /// Arms the one-shot timer that empties the PIN field after kPinFieldClearMs (set_timeout is protected).
  void clear_pin_field_later(std::function<void()> &&f) {
    this->set_timeout("pin_field_clear", kPinFieldClearMs, std::move(f));
  }
  /// Locks the settings at once.
  void lock();

  /// A PIN entry of the text entity. Returns the kEntry* outcome and logs only its text.
  int handle_entry(const char *entry, size_t length);

 protected:
  void publish_();
  int finish_write_();
  int write_entity_(const std::string &entity, const std::string &value);

  SettingsLockCore core_;
  bool enabled_{true};
  int last_outcome_{kActionOk};
  std::vector<Trigger<std::string> *> refused_triggers_;
#ifdef USE_BINARY_SENSOR
  binary_sensor::BinarySensor *unlocked_sensor_{nullptr};
#endif
#ifdef USE_SENSOR
  sensor::Sensor *seconds_left_sensor_{nullptr};
#endif
  bool unlocked_published_{false};
  bool last_unlocked_{false};
  bool seconds_published_{false};
  uint32_t last_seconds_{0};
};

#ifdef USE_TEXT
class SettingsLockText : public text::Text, public Parented<SettingsLock> {
 protected:
  void control(const std::string &value) override;
};
#endif

#ifdef USE_BUTTON
class SettingsLockButton : public button::Button, public Parented<SettingsLock> {
 protected:
  void press_action() override;
};
#endif

}  // namespace settings_lock
}  // namespace esphome
