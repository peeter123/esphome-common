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

    def test_compare_has_no_early_exit_and_waits_are_unsigned_elapsed(self):
        self.assertIn('difference |=', self.code)
        self.assertRegex(self.code, r'now_ms - window_start_ >= unlock_ms_')
        self.assertRegex(self.code, r'now_ms - block_start_ >= kBlockMs')
        body = re.search(r'for \(size_t i = 0; i < kPinLength; i\+\+\)\s*difference[^;]*;', self.code)
        self.assertIsNotNone(body, 'compare loop not found in check_')
        self.assertNotIn('return', body.group(0))
        self.assertNotIn('break', body.group(0))


if __name__ == '__main__':
    unittest.main()
