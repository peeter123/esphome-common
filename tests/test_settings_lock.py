"""Tests of the shared settings lock core: a host build of core_test.cpp and text checks on the header."""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
HEADER = os.path.join(ROOT, 'components', 'settings_lock', 'settings_lock_core.h')
TEST_SOURCE = os.path.join(HERE, 'settings_lock', 'core_test.cpp')
ZIG = ['uvx', '--from', 'ziglang==0.16.0', 'python', '-m', 'ziglang']
COMPONENT = os.path.join(ROOT, 'components', 'settings_lock')
COMPONENT_CPP = os.path.join(COMPONENT, 'settings_lock.cpp')
COMPONENT_H = os.path.join(COMPONENT, 'settings_lock.h')
PACKAGE = os.path.join(ROOT, 'packages', 'settings-lock.yml')
PACKAGE_BASE = os.path.join(ROOT, 'packages', 'settings-lock-base.yml')
PACKAGE_RUNTIME = os.path.join(ROOT, 'packages', 'settings-lock-runtime-pin.yml')
PACKAGE_DISABLED = os.path.join(ROOT, 'packages', 'settings-lock-disabled.yml')
ROOTS = os.path.join(HERE, 'settings_lock')
ESPHOME_VERSIONS = ('2026.9.1', '2026.10.2')


def read(path):
    with open(path, encoding='utf-8') as handle:
        return handle.read()


def strip_comments(text):
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    return re.sub(r'//[^\n]*', '', text)


class CoreHostTest(unittest.TestCase):
    def test_core_builds_and_passes_on_the_host(self):
        if shutil.which('uvx') is None:
            self.fail('uvx is not on PATH: cannot fetch the ziglang compiler')
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, 'core_test.exe' if sys.platform == 'win32' else 'core_test')
            try:
                version = subprocess.run(ZIG + ['version'], capture_output=True, text=True, timeout=600)
            except (OSError, subprocess.TimeoutExpired) as error:
                self.fail('ziglang==0.16.0 could not be fetched or run through uvx: %s' % error)
            if version.returncode != 0:
                self.fail('ziglang==0.16.0 could not be fetched or run through uvx: %s'
                          % (version.stderr or version.stdout)[-2000:])
            try:
                build = subprocess.run(
                    ZIG + ['c++', '-std=c++20', '-Wall', '-Wextra', '-Werror', '-o', exe, TEST_SOURCE],
                    capture_output=True, text=True, timeout=600)
            except (OSError, subprocess.TimeoutExpired) as error:
                self.fail('the ziglang compiler could not be run through uvx: %s' % error)
            self.assertEqual(
                build.returncode, 0,
                'building core_test.cpp failed (compiler fetched or run wrongly, or a compile error):\n%s%s'
                % (build.stdout[-2000:], build.stderr[-2000:]))
            try:
                run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            except (OSError, subprocess.TimeoutExpired) as error:
                self.fail('core_test could not be run: %s' % error)
            self.assertEqual(run.returncode, 0, 'core_test failed:\n%s%s' % (run.stdout, run.stderr))


class CoreHeaderTextTest(unittest.TestCase):
    def setUp(self):
        self.code = strip_comments(read(HEADER))

    def test_only_plain_standard_includes(self):
        includes = re.findall(r'#\s*include\s*([<"][^>"]+[>"])', self.code)
        self.assertEqual(sorted(includes), ['<cstddef>', '<cstdint>'])
        self.assertNotIn('esphome/', self.code)

    def test_no_strings_containers_or_formatting(self):
        for banned in ('std::string', 'std::vector', 'std::map', 'std::array', 'std::set',
                       'printf', 'snprintf', 'sprintf', 'std::cout', 'std::cerr', 'new ', 'malloc'):
            self.assertNotIn(banned, self.code, banned)

    def test_no_logging(self):
        self.assertIsNone(re.search(r'\bESP_LOG\w*|\bLOG\w*\s*\(|ESPHOME_LOG|\bTAG\b', self.code))

    def test_no_accessor_for_the_pin_or_an_entry(self):
        self.assertIsNone(re.search(r'\bpin\s*\(\s*\)\s*const', self.code))
        self.assertIsNone(re.search(r'\bconst\s+char\s*\*\s*(get_)?pin\w*\s*\(\s*\)', self.code))

    def test_no_pin_outcomes_and_texts_are_in_the_header_and_hold_no_pin(self):
        header = read(HEADER)
        self.assertRegex(header, r'constexpr int kEntryNoPin = 4;')
        self.assertRegex(header, r'constexpr int kActionNoPin = 7;')
        texts = {
            'entry_text': re.search(r'case kEntryNoPin: return "([^"]*)"', header),
            'action_text': re.search(r'case kActionNoPin: return "([^"]*)"', header),
        }
        for name, match in texts.items():
            self.assertIsNotNone(match, name)
            self.assertTrue(match.group(1).endswith('no PIN is held yet'), name)
            self.assertIsNone(re.search(r'\d', match.group(1)), name + ' holds a digit')
        self.assertIn('case kEntryNoPin: return kActionNoPin;', self.code)

    def test_no_pin_is_decided_between_malformed_and_the_compare(self):
        check = re.search(r'int check_\(.*?\n  \}', self.code, flags=re.S)
        self.assertIsNotNone(check, 'check_ not found')
        body = check.group(0)
        order = ['return kEntryBlocked', 'return kEntryMalformed', 'return kEntryNoPin', 'difference |=',
                 'return kEntryWrong']
        positions = [body.index(item) for item in order]
        self.assertEqual(positions, sorted(positions))

    def test_set_pin_compares_the_whole_pin_before_clearing(self):
        body = re.search(r'bool set_pin\(const char \*text\) \{.*?\n  \}', self.code, flags=re.S).group(0)
        self.assertLess(body.index('difference |='), body.index('clear_pin_()'))
        loop = re.search(r'for \(size_t i = 0; i < kPinLength; i\+\+\)\s*difference[^;]*;', body)
        self.assertIsNotNone(loop)
        self.assertNotIn('return', loop.group(0))
        self.assertNotIn('break', loop.group(0))

    def test_compare_has_no_early_exit_and_waits_are_unsigned_elapsed(self):
        self.assertIn('difference |=', self.code)
        self.assertRegex(self.code, r'now_ms - window_start_ >= unlock_ms_')
        self.assertRegex(self.code, r'now_ms - block_start_ >= kBlockMs')
        loops = re.findall(r'for \(size_t i = 0; i < kPinLength; i\+\+\)\s*difference[^;]*;', self.code)
        self.assertEqual(len(loops), 2, 'expected exactly 2 compare loops (set_pin and check_), found %d' % len(loops))
        for loop in loops:
            self.assertNotIn('return', loop)
            self.assertNotIn('break', loop)


def strip_yaml_comments(text):
    return '\n'.join(re.sub(r'(^|\s)#.*$', '', line) for line in text.splitlines())


def run_esphome(version, command, root_name):
    """Runs `uvx esphome==<version> <command> <root>` with the output captured, never shown. Returns (code, output)."""
    if shutil.which('uvx') is None:
        raise AssertionError('uvx is not on PATH: cannot fetch ESPHome %s' % version)
    try:
        done = subprocess.run(
            ['uvx', 'esphome==%s' % version, command, os.path.join(ROOTS, root_name + '.yml')],
            capture_output=True, text=True, timeout=900, cwd=ROOT,
            env=dict(os.environ, PYTHONDONTWRITEBYTECODE='1'))
    except (OSError, subprocess.TimeoutExpired) as error:
        raise AssertionError('ESPHome %s could not be fetched or run through uvx: %s' % (version, error))
    return done.returncode, done.stdout + done.stderr


class EsphomeConfigTest(unittest.TestCase):
    """`esphome config` (and `config-hash`, which generates the C++ in memory) of the host roots: nothing is compiled."""

    def accepted(self, command, root_name):
        for version in ESPHOME_VERSIONS:
            with self.subTest(version=version, root=root_name, command=command):
                code, output = run_esphome(version, command, root_name)
                self.assertEqual(code, 0, '%s of %s failed at ESPHome %s:\n%s'
                                 % (command, root_name, version, output[-1500:]))

    def refused(self, root_name, marker):
        for version in ESPHOME_VERSIONS:
            with self.subTest(version=version, root=root_name):
                code, output = run_esphome(version, 'config', root_name)
                self.assertNotEqual(code, 0, '%s was accepted at ESPHome %s' % (root_name, version))
                self.assertIn(marker, output, '%s failed at ESPHome %s for another reason:\n%s'
                              % (root_name, version, output[-1500:]))

    def test_enabled_root_is_valid(self):
        self.accepted('config', 'enabled')

    def test_ten_minute_unlock_time_is_valid(self):
        self.accepted('config', 'enabled-10min')

    def test_disabled_root_is_valid_without_a_pin(self):
        self.accepted('config', 'disabled')

    def test_runtime_pin_root_is_valid_without_a_pin_substitution(self):
        self.accepted('config', 'runtime-pin')

    def test_short_pin_is_refused(self):
        self.refused('short-pin', 'the PIN must be exactly 4 digits')

    def test_malformed_pin_is_refused(self):
        self.refused('bad-pin', 'the PIN must be exactly 4 digits')

    def test_unlock_time_of_5_seconds_is_refused(self):
        self.refused('unlock-5s', 'unlock_duration must be between 10s and 24h')

    def test_unlock_time_of_2_days_is_refused(self):
        self.refused('unlock-2d', 'unlock_duration must be between 10s and 24h')

    def test_code_generation_of_the_valid_roots(self):
        for root_name in ('enabled', 'enabled-10min', 'disabled', 'runtime-pin'):
            self.accepted('config-hash', root_name)

    def test_roots_hold_no_secret_reference(self):
        for name in os.listdir(ROOTS):
            if name.endswith('.yml'):
                self.assertNotIn('!secret', read(os.path.join(ROOTS, name)), name)


class PackageTextTest(unittest.TestCase):
    def setUp(self):
        self.package = strip_yaml_comments(read(PACKAGE))
        self.base = strip_yaml_comments(read(PACKAGE_BASE))
        self.runtime = strip_yaml_comments(read(PACKAGE_RUNTIME))
        self.disabled = strip_yaml_comments(read(PACKAGE_DISABLED))
        self.cpp = strip_comments(read(COMPONENT_CPP))
        self.header = strip_comments(read(COMPONENT_H))

    def test_packages_read_no_secret(self):
        for name, text in (('base', self.base), ('enabled', self.package), ('runtime', self.runtime),
                           ('disabled', self.disabled)):
            self.assertNotIn('!secret', text, name)

    def test_only_the_enabled_package_sets_a_pin(self):
        self.assertIn('pin: "${settings_pin}"', self.package)
        self.assertEqual(len(re.findall(r'^\s*pin:\s*"', self.package, flags=re.M)), 1)
        self.assertRegex(self.package, r'settings_lock:\n  pin: "\$\{settings_pin\}"\s*$')
        for name, text in (('base', self.base), ('runtime', self.runtime), ('disabled', self.disabled)):
            self.assertIsNone(re.search(r'^\s*pin:(?!\s*string\s*$)', text, flags=re.M), name)
            self.assertNotIn('settings_pin', text, name)

    def test_enabled_and_runtime_packages_include_the_base_and_hold_nothing_else(self):
        for name, text in (('enabled', self.package), ('runtime', self.runtime)):
            self.assertRegex(text, r'packages:\s+base: !include settings-lock-base\.yml', name)
            self.assertEqual(text.count('!include'), 1, name)
        self.assertEqual(re.findall(r'^([A-Za-z_]\w*):', self.runtime, flags=re.M), ['packages'])
        self.assertEqual(re.findall(r'^([A-Za-z_]\w*):', self.package, flags=re.M), ['packages', 'settings_lock'])

    def test_entity_names_and_the_action(self):
        for name in ('Settings PIN', 'Settings Lock', 'Settings Unlocked', 'Settings Unlock Seconds Left'):
            self.assertEqual(self.base.count('name: ' + name + '\n'), 1, name)
        self.assertNotIn('device_id', self.base)
        self.assertRegex(self.base, r'action: settings_write')
        for variable in ('pin', 'entity', 'value'):
            self.assertRegex(self.base, r'\n\s+%s: string\n' % variable)
        self.assertIn('api.respond', self.base)
        self.assertIn('outcome_text', self.base)

    def test_notification(self):
        self.assertIn('persistent_notification.create', self.base)
        self.assertIn('${settings_lock_title}', self.base)
        self.assertIn('${settings_lock_notification_id}', self.base)
        message = re.search(r'message: (.*)', self.base).group(1)
        self.assertIn('{{ setting }}', message)
        self.assertNotRegex(message.lower(), r'settings_pin|\bpin:')

    def test_unlock_time_substitution_and_no_pin_source(self):
        self.assertRegex(self.base, r'settings_lock_unlock_duration: 5min')
        self.assertIn('unlock_duration: ${settings_lock_unlock_duration}', self.base)
        self.assertIsNone(re.search(r'^\s*pin:(?!\s*string\s*$)', self.base, flags=re.M))
        self.assertNotRegex(self.base, r'\n\s*settings_pin:')

    def test_components_come_from_a_path_relative_to_the_package(self):
        for text in (self.base, self.disabled):
            self.assertRegex(text, r'type: local\s+path: \.\./components')
            self.assertIn('components: [settings_lock]', text)

    def test_disabled_package_holds_only_the_component_switch(self):
        keys = re.findall(r'^([A-Za-z_]\w*):', self.disabled, flags=re.M)
        self.assertEqual(keys, ['external_components', 'settings_lock'])
        self.assertRegex(self.disabled, r'settings_lock:\s+id: settings_guard\s+enabled: false')

    def test_platform_categories_classes_and_icons(self):
        def platform(name):
            return read(os.path.join(COMPONENT, name, '__init__.py'))
        text, button = platform('text'), platform('button')
        binary_sensor, sensor = platform('binary_sensor'), platform('sensor')
        self.assertIn('icon="mdi:form-textbox-password"', text)
        self.assertIn('entity_category=ENTITY_CATEGORY_CONFIG', text)
        self.assertIn('mode="PASSWORD"', text)
        self.assertIn('MAX_ENTRY_LENGTH = 8', text)
        self.assertIn('icon="mdi:lock"', button)
        self.assertIn('entity_category=ENTITY_CATEGORY_CONFIG', button)
        self.assertIn('device_class=DEVICE_CLASS_LOCK', binary_sensor)
        self.assertIn('entity_category=ENTITY_CATEGORY_DIAGNOSTIC', binary_sensor)
        self.assertIn('device_class=DEVICE_CLASS_DURATION', sensor)
        self.assertIn('entity_category=ENTITY_CATEGORY_DIAGNOSTIC', sensor)
        self.assertIn('unit_of_measurement=UNIT_SECOND', sensor)
        self.assertIn('accuracy_decimals=0', sensor)
        self.assertNotIn('state_class=', sensor)
        for source in (text, button, binary_sensor, sensor):
            self.assertIn('CONF_SETTINGS_LOCK_ID', source)

    def test_pin_field_publishes_the_busy_constant_at_once_and_the_idle_constant_later(self):
        body = re.search(r'void SettingsLockText::control\(const std::string &value\) \{(.*?)\n\}', self.cpp, flags=re.S)
        self.assertIsNotNone(body, 'SettingsLockText::control not found')
        body = body.group(1)
        busy = body.index('publish_state(kPinFieldBusy)')
        timeout = body.index('clear_pin_field_later(')
        idle = body.index('publish_state(kPinFieldIdle)')
        self.assertLess(busy, timeout)
        self.assertLess(timeout, idle)
        self.assertIn('kPinFieldClearMs', re.search(r'void clear_pin_field_later.*?\}', self.header, flags=re.S).group(0))
        self.assertIn('set_timeout("pin_field_clear", kPinFieldClearMs', self.header)
        self.assertNotIn('parent->set_timeout', self.cpp)
        self.assertEqual(len(re.findall(r'publish_state\(', body)), 2)
        self.assertEqual(len(re.findall(r'\bvalue\b', body)), 2, 'the entry is only handed to the lock')
        self.assertIn('handle_entry(value.c_str(), value.size())', body)

    def test_no_log_format_takes_the_entry_or_the_pin(self):
        allowed = re.compile(r'^(action_text\(outcome\)|entry_text\(outcome\)|name\.c_str\(\)|'
                             r'static_cast<unsigned>\(this->core_\.unlock_ms\(\) / 1000\)|'
                             r'YESNO\(this->core_\.has_pin\(\)\))$')
        count = 0
        for source in (self.cpp, self.header):
            for call in re.findall(r'ESP_LOG[A-Z]*\((.*?)\);', source, flags=re.S):
                count += 1
                parts = re.sub(r'\s+', ' ', call).split(', ', 2)
                self.assertEqual(parts[0], 'TAG')
                for argument in parts[2:]:
                    self.assertRegex(argument.strip(), allowed, 'log call: ' + call)
        self.assertGreaterEqual(count, 6)
        for text in (self.base, self.package, self.runtime):
            self.assertNotIn('ESP_LOG', text)
            self.assertNotIn('logger.log', text)

    def test_the_gate_uses_the_core_and_the_action_decides_in_the_specs_order(self):
        self.assertIn('this->core_.allow(millis())', self.cpp)
        self.assertRegex(self.cpp, r'bool SettingsLock::is_unlocked\(\) \{\s+if \(!this->enabled_\)\s+return false;')
        self.assertIn('not confirmed: the write did not pass the settings lock', read(HEADER))
        order = ['check_action_pin', 'get_number_by_key', 'get_switch_by_key', 'get_select_by_key']
        positions = [self.cpp.index(item) for item in order]
        self.assertEqual(positions, sorted(positions))
        self.assertIn('fnv1_hash_object_id(entity.c_str(), entity.size())', self.cpp)
        self.assertEqual(self.cpp.count('core_.arm_token()'), 3)
        self.assertNotIn('include_internal', self.cpp)


if __name__ == '__main__':
    unittest.main()
