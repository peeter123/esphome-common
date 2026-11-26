// Host test of components/settings_lock/settings_lock_core.h. Exit code 0 when
// every check passes.
#include <cstdio>
#include <cstring>

#include "../../components/settings_lock/settings_lock_core.h"

using namespace esphome::settings_lock;

static int g_failures = 0;
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      std::printf("FAIL line %d: %s\n", __LINE__, #cond); \
      g_failures++; \
    } \
  } while (0)

static int enter(SettingsLockCore &l, const char *pin, uint32_t now) { return l.enter(pin, std::strlen(pin), now); }
static int act(SettingsLockCore &l, const char *pin, uint32_t now) {
  return l.check_action_pin(pin, std::strlen(pin), now);
}

// Unlock time
static void test_unlock_time() {
  SettingsLockCore l(600000);
  l.set_pin("4711");
  CHECK(enter(l, "4711", 1000) == kEntryUnlocked);
  CHECK(l.seconds_left(1000) == 600);
  CHECK(l.write_allowed(1000 + 599999));
  CHECK(!l.write_allowed(1000 + 600000));
  SettingsLockCore d;
  CHECK(d.unlock_ms() == 300000);  // the default is 5 minutes
}

// Lock rules
static void test_lock_rules() {
  SettingsLockCore l;
  l.set_pin("4711");
  CHECK(!l.unlocked());  // boot
  CHECK(!l.write_allowed(0));
  CHECK(enter(l, "4711", 0) == kEntryUnlocked);
  CHECK(l.write_allowed(299999));
  CHECK(!l.write_allowed(300000));  // unlock and relock
  CHECK(!l.unlocked());

  // a write restarts the window
  enter(l, "4711", 1000000);
  CHECK(l.write_allowed(1000000 + 240000));
  l.accept_write(1000000 + 240000);
  CHECK(l.write_allowed(1000000 + 240000 + 299999));
  CHECK(!l.write_allowed(1000000 + 240000 + 300000));
  // a write while locked starts nothing
  l.accept_write(5000000);
  CHECK(!l.unlocked());

  // wrong PIN, then the correct PIN within 5 s
  SettingsLockCore w;
  w.set_pin("4711");
  CHECK(enter(w, "0000", 100) == kEntryWrong);
  CHECK(enter(w, "4711", 4000) == kEntryBlocked);
  CHECK(!w.unlocked());
  CHECK(enter(w, "4711", 5099) == kEntryBlocked);
  CHECK(enter(w, "4711", 5100) == kEntryUnlocked);

  // every wrong digit is wrong
  for (size_t i = 0; i < 4; i++) {
    SettingsLockCore e;
    e.set_pin("4711");
    char p[5] = "4711";
    p[i] = p[i] == '9' ? '8' : (char) (p[i] + 1);
    CHECK(enter(e, p, 0) == kEntryWrong);
  }

  // a wrong PIN ends an open window
  SettingsLockCore o;
  o.set_pin("4711");
  enter(o, "4711", 0);
  CHECK(o.unlocked());
  CHECK(enter(o, "1111", 10) == kEntryWrong);
  CHECK(!o.unlocked());
  CHECK(o.seconds_left(10) == 0);

  // malformed entries change nothing (also an open window) and block nothing
  SettingsLockCore m;
  m.set_pin("4711");
  const char *bad[] = {"12a4", "12345", "123", "", "12 4", "\xD9\xA1\xD9\xA2\xD9\xA3\xD9\xA4"};
  for (const char *e : bad)
    CHECK(enter(m, e, 0) == kEntryMalformed);
  CHECK(!m.unlocked() && !m.blocked());
  CHECK(enter(m, "4711", 1) == kEntryUnlocked);
  for (const char *e : bad)
    CHECK(enter(m, e, 2) == kEntryMalformed);
  CHECK(m.unlocked() && !m.blocked());

  // the block applies even to malformed entries
  SettingsLockCore b;
  b.set_pin("4711");
  enter(b, "9999", 0);
  CHECK(enter(b, "12a4", 1000) == kEntryBlocked);
  CHECK(enter(b, "12a4", 5000) == kEntryMalformed);

  // the lock button locks, reports 0 and starts no block
  SettingsLockCore k;
  k.set_pin("4711");
  enter(k, "4711", 0);
  CHECK(k.force_lock());
  CHECK(!k.unlocked() && k.seconds_left(1) == 0);
  CHECK(!k.force_lock());
  CHECK(!k.blocked());
  CHECK(enter(k, "4711", 2) == kEntryUnlocked);
}

// Clock wrap: the entry is 1 minute before the 32-bit millisecond clock wraps
static void wrap_case(uint32_t unlock_ms) {
  const uint32_t start = 0xFFFFFFFFu - 59999u;  // 60000 ms before the wrap
  SettingsLockCore l(unlock_ms);
  l.set_pin("4711");
  CHECK(enter(l, "4711", start) == kEntryUnlocked);
  CHECK(l.seconds_left(start) == unlock_ms / 1000);
  CHECK(l.seconds_left(start + 60000u) == (unlock_ms - 60000) / 1000);
  CHECK(l.write_allowed(start + 59999u));         // still before the wrap
  CHECK(l.write_allowed(start + 60000u));         // after the wrap (0)
  CHECK(l.write_allowed(start + (unlock_ms - 1)));
  CHECK(l.seconds_left(start + (unlock_ms - 1)) == 1);
  CHECK(!l.write_allowed(start + unlock_ms));
  CHECK(l.seconds_left(start + unlock_ms) == 0);
  CHECK(!l.unlocked());
  // the 5 s block across the wrap
  SettingsLockCore w(unlock_ms);
  w.set_pin("4711");
  const uint32_t t = 0xFFFFFFFFu - 1999u;
  CHECK(enter(w, "0000", t) == kEntryWrong);
  CHECK(enter(w, "4711", t + 1000u) == kEntryBlocked);
  CHECK(enter(w, "4711", t + 4999u) == kEntryBlocked);
  CHECK(enter(w, "4711", t + 5000u) == kEntryUnlocked);
  // the poll reports the expiry once
  CHECK(!w.poll(t + 5000u + unlock_ms - 1));
  CHECK(w.poll(t + 5000u + unlock_ms));
  CHECK(!w.poll(t + 5000u + unlock_ms + 1));
}

static void test_clock_wrap() {
  wrap_case(300000);    // 5 minutes
  wrap_case(86400000);  // 24 hours
}

// PIN source
static void test_pin_source() {
  SettingsLockCore n;  // no PIN held: nothing unlocks
  CHECK(!n.has_pin());
  CHECK(enter(n, "0000", 0) == kEntryNoPin);
  CHECK(!n.unlocked() && !n.blocked());
  SettingsLockCore a;
  CHECK(!a.set_pin("123"));
  CHECK(!a.set_pin("12ab"));
  CHECK(!a.set_pin("12345"));
  CHECK(!a.set_pin(""));
  CHECK(!a.set_pin(nullptr));
  CHECK(!a.has_pin());
  CHECK(enter(a, "0000", 10000) == kEntryNoPin);
  CHECK(!a.unlocked());
  CHECK(act(a, "0000", 20000) == kActionNoPin);
  // a valid PIN handed over at run time works; a refused one drops it again
  SettingsLockCore r;
  CHECK(r.set_pin("0042"));
  CHECK(r.has_pin());
  CHECK(enter(r, "0042", 0) == kEntryUnlocked);
  CHECK(!r.set_pin("bad"));
  CHECK(!r.has_pin() && !r.unlocked());
  CHECK(enter(r, "0042", 10000) == kEntryNoPin);
}

// Lock entities: the countdown
static void test_countdown() {
  SettingsLockCore l;
  l.set_pin("4711");
  CHECK(l.seconds_left(0) == 0);  // locked
  enter(l, "4711", 1000);
  CHECK(l.seconds_left(1000 + 61000) == 239);
  CHECK(l.seconds_left(1000 + 61001) == 239);  // rounded up
  CHECK(l.seconds_left(1000 + 60999) == 240);
  CHECK(l.seconds_left(1000 + 299999) == 1);
  CHECK(l.seconds_left(1000 + 300000) == 0);  // 0 after expiry, even without a poll
  CHECK(l.unlocked());                        // not yet noticed
  CHECK(l.seconds_left(1000 + 400000) == 0);  // past the window, before any poll
  CHECK(l.unlocked());                        // expiry not noticed yet
  CHECK(l.poll(1000 + 300000));               // the poll notices it once
  CHECK(!l.unlocked());
  CHECK(!l.poll(1000 + 300001));
  CHECK(l.seconds_left(1000 + 300001) == 0);
}

// PIN field clears itself
static void test_pin_field() {
  CHECK(std::strcmp(kPinFieldBusy, " ") == 0);
  CHECK(std::strcmp(kPinFieldIdle, "") == 0);
  CHECK(kPinFieldClearMs == 500);
  CHECK(kBlockMs == 5000);
}

// Generic write action: decision steps 1 to 3
static void test_action_decision() {
  // 3: wrong PIN counts as a wrong entry: locks, blocks 5 s, also a correct one
  SettingsLockCore l;
  l.set_pin("4711");
  enter(l, "4711", 0);
  CHECK(act(l, "0000", 100) == kActionWrong);
  CHECK(!l.unlocked());
  CHECK(enter(l, "4711", 2000) == kEntryBlocked);
  // 1: blocked, even for a correct or a malformed PIN
  CHECK(act(l, "4711", 2000) == kActionBlocked);
  CHECK(act(l, "12a4", 2000) == kActionBlocked);
  CHECK(act(l, "4711", 5100) == kActionOk);  // block over

  // 2: malformed: lock unchanged, no block, open window survives
  SettingsLockCore m;
  m.set_pin("4711");
  enter(m, "4711", 0);
  CHECK(act(m, "12345", 10) == kActionMalformed);
  CHECK(act(m, "", 10) == kActionMalformed);
  CHECK(m.unlocked() && !m.blocked());
  CHECK(act(m, "4711", 11) == kActionOk);

  // a correct PIN in the action neither unlocks nor restarts the window
  SettingsLockCore c;
  c.set_pin("4711");
  CHECK(act(c, "4711", 0) == kActionOk);
  CHECK(!c.unlocked() && !c.write_allowed(0));
  enter(c, "4711", 1000);
  CHECK(act(c, "4711", 200000) == kActionOk);
  CHECK(!c.write_allowed(1000 + 300000));  // the window was not restarted

  // outcome texts exist for every outcome and hold no PIN
  const char *pins[] = {"4711", "0000", "1111"};
  for (int o = kActionOk; o <= kActionNoPin; o++) {
    const char *t = action_text(o);
    CHECK(std::strcmp(t, "?") != 0);
    for (const char *p : pins)
      CHECK(std::strstr(t, p) == nullptr);
  }
  for (int e = kEntryUnlocked; e <= kEntryNoPin; e++) {
    const char *t = entry_text(e);
    CHECK(std::strcmp(t, "?") != 0);
    for (const char *p : pins)
      CHECK(std::strstr(t, p) == nullptr);
  }
  CHECK(kActionBlocked == 1 && kActionMalformed == 2 && kActionWrong == 3);
  CHECK(kActionNoEntity == 4 && kActionBadValue == 5 && kActionNotGated == 6 && kActionNoPin == 7);
  CHECK(kEntryUnlocked == 0 && kEntryWrong == 1 && kEntryBlocked == 2 && kEntryMalformed == 3 && kEntryNoPin == 4);
}

// No PIN held: refused, and nothing changes
static void test_no_pin() {
  SettingsLockCore l;
  CHECK(enter(l, "4711", 0) == kEntryNoPin);
  CHECK(!l.unlocked() && !l.blocked());
  CHECK(enter(l, "4711", 1) == kEntryNoPin);  // no block: the next entry is looked at again
  CHECK(act(l, "4711", 2) == kActionNoPin);
  CHECK(!l.blocked() && !l.unlocked());
  CHECK(enter(l, "12a4", 3) == kEntryMalformed);  // malformed is decided before no PIN
  CHECK(act(l, "12345", 3) == kActionMalformed);
  CHECK(std::strcmp(entry_text(kEntryNoPin), "entry refused: no PIN is held yet") == 0);
  CHECK(std::strcmp(action_text(kActionNoPin), "refused: no PIN is held yet") == 0);
  // a correct entry right after the PIN arrives unlocks at once
  CHECK(l.set_pin("4711"));
  CHECK(enter(l, "4711", 4) == kEntryUnlocked);
  CHECK(l.unlocked());

  // a block still comes first
  SettingsLockCore b;
  b.set_pin("4711");
  CHECK(enter(b, "0000", 0) == kEntryWrong);
  b.set_pin(nullptr);  // the PIN is cleared while entries are blocked
  CHECK(enter(b, "4711", 100) == kEntryBlocked);
  CHECK(act(b, "4711", 100) == kActionBlocked);
  CHECK(enter(b, "4711", 5000) == kEntryNoPin);

  // after a refused hand-over an open window is gone and the action is refused as no PIN
  SettingsLockCore w;
  w.set_pin("4711");
  enter(w, "4711", 0);
  w.set_pin("12ab");
  CHECK(!w.has_pin() && !w.unlocked());
  CHECK(act(w, "4711", 10) == kActionNoPin);
  CHECK(!w.unlocked() && !w.blocked());
}

// set_pin: the PIN already held changes nothing; any other hand-over locks
static void test_set_pin_rules() {
  // the same PIN while unlocked: stays unlocked, the window is not restarted
  SettingsLockCore s(300000);
  s.set_pin("4711");
  enter(s, "4711", 1000);
  CHECK(s.set_pin("4711"));
  CHECK(s.has_pin() && s.unlocked());
  CHECK(s.seconds_left(1000 + 200000) == 100);
  CHECK(s.set_pin("4711"));  // again, late in the window
  CHECK(s.write_allowed(1000 + 299999));
  CHECK(!s.write_allowed(1000 + 300000));  // the original window ran out on time
  CHECK(!s.unlocked());
  CHECK(enter(s, "4711", 400000) == kEntryUnlocked);  // the PIN is still held

  // the same PIN while locked: still locked, still held
  SettingsLockCore k;
  k.set_pin("4711");
  CHECK(k.set_pin("4711"));
  CHECK(!k.unlocked() && k.has_pin());

  // a different PIN while unlocked locks; only the new PIN unlocks
  SettingsLockCore d;
  d.set_pin("4711");
  enter(d, "4711", 0);
  CHECK(d.set_pin("4712"));
  CHECK(!d.unlocked() && d.has_pin() && !d.blocked());
  CHECK(enter(d, "4711", 10) == kEntryWrong);
  CHECK(enter(d, "4712", 5010) == kEntryUnlocked);

  // a malformed hand-over clears the PIN and locks
  SettingsLockCore m;
  m.set_pin("4711");
  enter(m, "4711", 0);
  CHECK(!m.set_pin("47112"));
  CHECK(!m.has_pin() && !m.unlocked());
  CHECK(enter(m, "4711", 10) == kEntryNoPin);

  // nullptr clears the PIN and locks
  SettingsLockCore n;
  n.set_pin("4711");
  enter(n, "4711", 0);
  CHECK(!n.set_pin(nullptr));
  CHECK(!n.has_pin() && !n.unlocked());
  CHECK(enter(n, "4711", 10) == kEntryNoPin);
  CHECK(n.set_pin("4711"));  // after a clear, the same text is a new PIN, still locked
  CHECK(!n.unlocked() && n.has_pin());
}

// Token rules
static void test_token() {
  SettingsLockCore l;
  l.set_pin("4711");
  CHECK(!l.token_armed());
  l.arm_token();
  CHECK(l.token_armed());
  CHECK(l.write_allowed(0));  // allowed while locked
  CHECK(!l.unlocked());
  l.accept_write(0);          // uses the token up
  CHECK(!l.token_armed());
  CHECK(!l.write_allowed(1));  // a second write is refused
  CHECK(!l.unlocked());        // never unlocks

  // no window restart
  enter(l, "4711", 10000);
  l.arm_token();
  l.accept_write(10000 + 200000);
  CHECK(!l.token_armed());
  CHECK(!l.write_allowed(10000 + 300000));  // the original window ran out on time

  // disarm is the backstop when no write happened
  l.arm_token();
  l.disarm_token();
  CHECK(!l.write_allowed(1000000));

  // the token does not leak into an ordinary write after being used up
  SettingsLockCore o;
  o.set_pin("4711");
  enter(o, "4711", 0);
  o.arm_token();
  o.accept_write(100000);
  CHECK(o.write_allowed(299999));  // the window started at 0, not at 100000
  CHECK(!o.write_allowed(300000));
}

// The gate
static void test_allow() {
  SettingsLockCore l;
  l.set_pin("4711");
  CHECK(!l.allow(0));  // locked refuses
  CHECK(!l.unlocked());
  enter(l, "4711", 1000);
  CHECK(l.allow(1000 + 240000));  // unlocked accepts and restarts
  CHECK(l.allow(1000 + 240000 + 299999));
  CHECK(!l.allow(1000 + 240000 + 299999 + 300000));
  // token: accepts once without restart; the second call is refused
  enter(l, "4711", 2000000);
  l.arm_token();
  CHECK(l.allow(2000000 + 200000));
  CHECK(!l.token_armed());
  CHECK(!l.allow(2000000 + 300000));  // the token write did not restart the window
  SettingsLockCore t;
  t.set_pin("4711");
  t.arm_token();
  CHECK(t.allow(5));
  CHECK(!t.allow(6));
  CHECK(!t.unlocked());
}

int main() {
  test_unlock_time();
  test_lock_rules();
  test_clock_wrap();
  test_pin_source();
  test_countdown();
  test_pin_field();
  test_action_decision();
  test_no_pin();
  test_set_pin_rules();
  test_token();
  test_allow();
  if (g_failures != 0) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("all checks passed\n");
  return 0;
}
