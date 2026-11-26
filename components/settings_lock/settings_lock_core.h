#pragma once
// State machine of the shared settings PIN lock, without ESPHome.
//
// A correct 4-digit PIN unlocks the guarded settings for the unlock time given
// to the constructor, restarted by each accepted write; a wrong PIN locks them
// (also an open window) and refuses further entries for kBlockMs; an entry while
// no PIN is held is refused and changes nothing; the lock is engaged after
// construction and by force_lock(). Every wait is a flag plus an
// unsigned elapsed time (now - start >= limit), so the wrap of the 32-bit
// millisecond clock plays no part. Neither the held PIN nor an entry has an
// accessor and nothing here logs: the caller logs only an outcome's text.
#include <cstddef>
#include <cstdint>

namespace esphome {
namespace settings_lock {

constexpr uint32_t kDefaultUnlockMs = 300000;  // 5 minutes
constexpr uint32_t kBlockMs = 5000;            // entries refused after a wrong PIN
constexpr size_t kPinLength = 4;

// The PIN field's self-clearing sequence: publish kPinFieldBusy at once, then
// kPinFieldIdle after kPinFieldClearMs.
constexpr const char *kPinFieldBusy = " ";
constexpr const char *kPinFieldIdle = "";
constexpr uint32_t kPinFieldClearMs = 500;

// What a PIN check came to (field entry and write action alike).
constexpr int kEntryUnlocked = 0;   // field entry: the PIN matched, writes accepted for the unlock time
constexpr int kEntryWrong = 1;      // the PIN did not match: locked, entries blocked for kBlockMs
constexpr int kEntryBlocked = 2;    // a wrong PIN still blocks entries; the entry was not looked at
constexpr int kEntryMalformed = 3;  // not exactly 4 decimal digits; the lock state is unchanged
constexpr int kEntryNoPin = 4;      // well formed, but no PIN is held yet; the lock state is unchanged

inline const char *entry_text(int entry) {
  switch (entry) {
    case kEntryUnlocked: return "settings unlocked";
    case kEntryWrong: return "wrong PIN: settings locked, entries blocked for 5 s";
    case kEntryBlocked: return "entry ignored: blocked after a wrong PIN";
    case kEntryMalformed: return "entry refused: a PIN is exactly 4 digits";
    case kEntryNoPin: return "entry refused: no PIN is held yet";
    default: return "?";
  }
}

// Outcomes of the generic write action, in the spec's order. The core decides
// kActionBlocked, kActionMalformed, kActionNoPin and kActionWrong; the caller
// decides the entity-dependent ones after a kActionOk.
constexpr int kActionOk = 0;
constexpr int kActionBlocked = 1;    // 1: entries are blocked after a wrong PIN
constexpr int kActionMalformed = 2;  // 2: the PIN is not exactly 4 digits (lock unchanged)
constexpr int kActionWrong = 3;      // 3: wrong PIN, counts as a wrong entry
constexpr int kActionNoEntity = 4;   // 4: caller, no such entity
constexpr int kActionBadValue = 5;   // 5: caller, the value does not suit the entity
constexpr int kActionNotGated = 6;   // 6: caller, the write did not reach the lock's gate
constexpr int kActionNoPin = 7;      // 7: no PIN is held yet (lock unchanged); decided after 2 and before 3

// Texts for the response and the log; none contains a PIN.
inline const char *action_text(int outcome) {
  switch (outcome) {
    case kActionOk: return "ok";
    case kActionBlocked: return "refused: entries are blocked after a wrong PIN";
    case kActionMalformed: return "refused: a PIN is exactly 4 digits";
    case kActionNoPin: return "refused: no PIN is held yet";
    case kActionWrong: return "refused: wrong PIN, settings locked, entries blocked for 5 s";
    case kActionNoEntity: return "refused: no such entity";
    case kActionBadValue: return "refused: the value does not suit the entity";
    case kActionNotGated: return "not confirmed: the write did not pass the settings lock (the project refused it, or the entity is not guarded)";
    default: return "?";
  }
}

class SettingsLockCore {
 public:
  explicit SettingsLockCore(uint32_t unlock_ms = kDefaultUnlockMs) : unlock_ms_(unlock_ms) { clear_pin_(); }

  static bool pin_well_formed(const char *text, size_t length) {
    if (text == nullptr || length != kPinLength)
      return false;
    for (size_t i = 0; i < length; i++) {
      if (text[i] < '0' || text[i] > '9')
        return false;
    }
    return true;
  }

  // Hands over the PIN (a NUL-terminated string). Handing over the PIN already
  // held changes nothing: an open window stays open and is not restarted (the
  // whole PIN is compared, with no early exit). Any other hand-over, valid or
  // not, ends an open window. Anything but exactly 4 decimal digits is refused:
  // no PIN is held, the settings are locked, false.
  bool set_pin(const char *text) {
    size_t length = 0;
    if (text != nullptr) {
      while (length <= kPinLength && text[length] != '\0')
        length++;
    }
    if (pin_set_ && pin_well_formed(text, length)) {
      unsigned char difference = 0;
      for (size_t i = 0; i < kPinLength; i++)
        difference |= (unsigned char) ((unsigned char) text[i] ^ (unsigned char) pin_[i]);
      if (difference == 0)
        return true;
    }
    clear_pin_();
    unlocked_ = false;
    if (!pin_well_formed(text, length))
      return false;
    for (size_t i = 0; i < kPinLength; i++)
      pin_[i] = text[i];
    pin_set_ = true;
    return true;
  }

  bool has_pin() const { return pin_set_; }

  // Ends the window and the block once their time is up.
  void expire(uint32_t now_ms) {
    if (unlocked_ && now_ms - window_start_ >= unlock_ms_)
      unlocked_ = false;
    if (blocked_ && now_ms - block_start_ >= kBlockMs)
      blocked_ = false;
  }

  // A PIN is entered in the field. The whole entry is compared, with no early exit.
  int enter(const char *text, size_t length, uint32_t now_ms) {
    int result = check_(text, length, now_ms);
    if (result == kMatch_) {
      unlocked_ = true;
      window_start_ = now_ms;
      return kEntryUnlocked;
    }
    return result;
  }

  // The PIN of a write action is checked. Blocked, malformed, no PIN held and
  // wrong are decided here (a wrong one locks like a wrong field entry); a correct one
  // changes nothing: no unlock, no restart of the window.
  int check_action_pin(const char *text, size_t length, uint32_t now_ms) {
    switch (check_(text, length, now_ms)) {
      case kEntryBlocked: return kActionBlocked;
      case kEntryMalformed: return kActionMalformed;
      case kEntryNoPin: return kActionNoPin;
      case kEntryWrong: return kActionWrong;
      case kMatch_: return kActionOk;
      default: return kActionWrong;  // fail closed
    }
  }

  // Expiry check. True only when this call noticed the expiry: the settings
  // were unlocked and are not any more.
  bool poll(uint32_t now_ms) {
    bool was_unlocked = unlocked_;
    expire(now_ms);
    return was_unlocked && !unlocked_;
  }

  // The lock button. True when the settings were unlocked. Starts no block.
  bool force_lock() {
    bool was_unlocked = unlocked_;
    unlocked_ = false;
    return was_unlocked;
  }

  bool unlocked() const { return unlocked_; }
  bool blocked() const { return blocked_; }
  uint32_t unlock_ms() const { return unlock_ms_; }

  // Seconds of the window left, rounded up; 0 when locked or run out.
  uint32_t seconds_left(uint32_t now_ms) const {
    if (!unlocked_)
      return 0;
    uint32_t elapsed = now_ms - window_start_;
    if (elapsed >= unlock_ms_)
      return 0;
    return (unlock_ms_ - elapsed + 999) / 1000;
  }

  // The one-write token: armed around one synchronous write, it allows that
  // write although the settings are locked. It never unlocks and never
  // restarts the window.
  void arm_token() { token_ = true; }
  void disarm_token() { token_ = false; }
  bool token_armed() const { return token_; }

  // True when a guarded write is allowed now: unlocked, or the token is armed.
  bool write_allowed(uint32_t now_ms) {
    expire(now_ms);
    return unlocked_ || token_;
  }

  // The gate: write_allowed() then accept_write(). True when the write may go
  // ahead; the token is used up without restarting the window, or the ordinary
  // write restarts it. Nothing changes when the write is refused.
  bool allow(uint32_t now_ms) {
    if (!write_allowed(now_ms))
      return false;
    accept_write(now_ms);
    return true;
  }

  // A write was allowed: when the armed token is what allowed it, the token is
  // used up (one write per arming) and the window is not restarted; otherwise
  // the ordinary write restarts the window.
  void accept_write(uint32_t now_ms) {
    if (token_) {
      token_ = false;
      return;
    }
    expire(now_ms);
    if (unlocked_)
      window_start_ = now_ms;
  }

 private:
  static constexpr int kMatch_ = 100;

  void clear_pin_() {
    pin_set_ = false;
    for (size_t i = 0; i < kPinLength; i++)
      pin_[i] = '0';
  }

  // Shared by the field and the action, decided in this order: kEntryBlocked,
  // kEntryMalformed, kEntryNoPin (no PIN held; changes nothing), kEntryWrong
  // (locks and blocks) or kMatch_ (changes nothing).
  int check_(const char *text, size_t length, uint32_t now_ms) {
    expire(now_ms);
    if (blocked_)
      return kEntryBlocked;
    if (!pin_well_formed(text, length))
      return kEntryMalformed;
    if (!pin_set_)
      return kEntryNoPin;
    unsigned char difference = 0;
    for (size_t i = 0; i < kPinLength; i++)
      difference |= (unsigned char) ((unsigned char) text[i] ^ (unsigned char) pin_[i]);
    if (difference == 0)
      return kMatch_;
    // A wrong PIN ends an open window as well.
    unlocked_ = false;
    blocked_ = true;
    block_start_ = now_ms;
    return kEntryWrong;
  }

  uint32_t unlock_ms_;
  char pin_[kPinLength];
  bool pin_set_{false};
  bool unlocked_{false};
  uint32_t window_start_{0};
  bool blocked_{false};
  uint32_t block_start_{0};
  bool token_{false};
};

}  // namespace settings_lock
}  // namespace esphome
