"""Offline configure/link tests for the Linux plugin's WPE SDK contract."""

import os
import platform
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


MODULE = Path(__file__).resolve().parents[1] / "cmake/WpeSdk.cmake"


class WpeSdkConfigureTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="wpe-sdk-contract-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.sdk = self.root / "sdk"
        self.lib = self.sdk / "lib"
        self.pc = self.lib / "pkgconfig"
        self.headers = self.sdk / "include/wpe"
        for directory in (self.pc, self.headers / "headless"):
            directory.mkdir(parents=True)
        self.empty = self.root / "empty"
        self.empty.mkdir()
        self.project = self.root / "project"
        self.project.mkdir()
        (self.project / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.10)\n"
            "project(wpe_contract LANGUAGES CXX)\n"
            f'include("{MODULE}")\n'
            "if(HAVE_WPE_PLATFORM)\n"
            '  file(WRITE "${CMAKE_BINARY_DIR}/backend" "platform")\n'
            "else()\n"
            '  file(WRITE "${CMAKE_BINARY_DIR}/backend" "fdo")\n'
            "endif()\n"
            'file(WRITE "${CMAKE_BINARY_DIR}/dirs" "${INAPPWEBVIEW_WPE_LIBRARY_DIRS}")\n'
            'file(WRITE "${CMAKE_BINARY_DIR}/bundle" "${INAPPWEBVIEW_WPE_BUNDLE}")\n',
            encoding="utf-8",
        )
        self.env = {**os.environ, "PKG_CONFIG_PATH": "", "PKG_CONFIG_LIBDIR": str(self.pc),
                    "XDG_DATA_HOME": str(self.root / "data"), "HOME": str(self.root / "home")}
        self.prepare_sdk()

    def package(self, name, library, version):
        (self.pc / f"{name}.pc").write_text(
            f"prefix={self.sdk}\n"
            "libdir=${prefix}/lib\nincludedir=${prefix}/include\n"
            f"Name: {name}\nDescription: WPE configure fixture\nVersion: {version}\n"
            f"Libs: -L${{libdir}} -l{library}\nCflags: -I${{includedir}}\n",
            encoding="utf-8",
        )

    def shared_library(self, name, symbols):
        source = "\n".join(f'extern "C" void {symbol}() {{}}' for symbol in symbols)
        real = self.lib / f"lib{name}.so.1.0"
        subprocess.run(
            ["c++", "-x", "c++", "-shared", "-fPIC", f"-Wl,-soname,lib{name}.so.1",
             "-o", real, "-"],
            input=source, text=True, check=True, capture_output=True,
        )
        for alias, target in ((f"lib{name}.so.1", real.name), (f"lib{name}.so", f"lib{name}.so.1")):
            link = self.lib / alias
            if not link.is_symlink():
                link.symlink_to(target)
        return real

    def prepare_sdk(self, *, platform=True, headless=True, theme=True, fdo=False, version="2.54.5"):
        (self.headers / "webkit.h").write_text(
            'struct WebKitWebView; struct WebKitColor;\n'
            'extern "C" void webkit_network_session_get_default();\n'
            'extern "C" void webkit_web_view_get_theme_color(WebKitWebView*, WebKitColor*);\n'
            'extern "C" void webkit_web_view_get_wpe_view(WebKitWebView*);\n',
            encoding="utf-8",
        )
        (self.headers / "wpe.h").write_text(
            'extern "C" void wpe_loader_init(const char*);\n', encoding="utf-8",
        )
        (self.headers / "wpe-platform.h").touch()
        (self.headers / "headless/wpe-headless.h").write_text(
            'extern "C" void wpe_display_headless_new();\n', encoding="utf-8",
        )
        symbols = ["webkit_network_session_get_default"]
        if theme:
            symbols.append("webkit_web_view_get_theme_color")
        if platform:
            symbols.append("webkit_web_view_get_wpe_view")
        if headless:
            symbols.append("wpe_display_headless_new")
        self.shared_library("WPEWebKit-2.0", symbols)
        self.shared_library("wpe-1.0", ["wpe_loader_init"])
        self.package("wpe-webkit-2.0", "WPEWebKit-2.0", version)
        self.package("wpe-1.0", "wpe-1.0", "1.16.3")
        for package in ("wpe-platform-2.0", "wpe-platform-headless-2.0"):
            self.package(package, "WPEWebKit-2.0", version)
        if fdo:
            (self.headers / "fdo.h").write_text(
                'extern "C" void wpe_view_backend_exportable_fdo_get_view_backend(void*);\n',
                encoding="utf-8",
            )
            self.shared_library("WPEBackend-fdo-1.0", ["wpe_view_backend_exportable_fdo_get_view_backend"])
            self.package("wpebackend-fdo-1.0", "WPEBackend-fdo-1.0", "1.14.4")

    def configure(self, build="build", *, env=None, prefix=False):
        arguments = ["cmake", "-S", self.project, "-B", self.root / build]
        if prefix:
            arguments.append(f"-DCMAKE_PREFIX_PATH={self.sdk}")
        return subprocess.run(
            arguments, env=self.env if env is None else env,
            capture_output=True, text=True,
        )

    def backend(self, build="build"):
        return (self.root / build / "backend").read_text()

    def reject(self, message):
        result = self.configure()
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn(message, " ".join(result.stderr.split()))

    def test_fixed_prefix_probe_matches_plugin_selection(self):
        env = {**self.env, "PKG_CONFIG_LIBDIR": str(self.empty)}
        for source, name in ((MODULE.parent / "check_wpe", "check"), (self.project, "plugin")):
            result = subprocess.run(
                ["cmake", "-S", source, "-B", self.root / name,
                 f"-DFLUTTER_INAPPWEBVIEW_WPE_PREFIX={self.sdk}"],
                env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.root / "check/selection").read_text().splitlines(),
                         ["wpe-webkit-2.0", "2.54.5", str(self.lib)])
        self.assertEqual((self.root / "plugin/dirs").read_text(), str(self.lib))
        self.assertEqual((self.root / "plugin/bundle").read_text(), "")
        self.assertFalse((self.sdk / "ready").exists())

    def test_switching_to_fixed_runtime_requires_fresh_build(self) -> None:
        first = self.configure()
        self.assertEqual(first.returncode, 0, first.stderr)
        result = subprocess.run(
            ["cmake", "-S", self.project, "-B", self.root / "build",
             f"-DFLUTTER_INAPPWEBVIEW_WPE_PREFIX={self.sdk}"],
            env=self.env, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("WPE SDK selection changed", result.stderr)

    def test_registration_rejects_external_prefix_option(self) -> None:
        for value in ("", str(self.sdk)):
            with self.subTest(prefix=value):
                result = subprocess.run(
                    ["cmake", "-S", MODULE.parent / "prepare_wpe", "-B", self.root / "prepare",
                     f"-DFLUTTER_INAPPWEBVIEW_WPE_PREFIX={value}"],
                    env={**self.env, "PKG_CONFIG_LIBDIR": str(self.empty)}, capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("prepare_wpe does not accept", result.stderr)
                self.assertFalse((self.sdk / "ready").exists())

    def test_explicit_prefix_cannot_borrow_system_webkit(self):
        (self.pc / "wpe-webkit-2.0.pc").rename(self.empty / "wpe-webkit-2.0.pc")
        result = subprocess.run(
            ["cmake", "-S", MODULE.parent / "check_wpe", "-B", self.root / "check",
             f"-DFLUTTER_INAPPWEBVIEW_WPE_PREFIX={self.sdk}"],
            env={**self.env, "PKG_CONFIG_LIBDIR": str(self.empty)}, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("No WPE WebKit development files", result.stderr)

    def test_native_checks_ignore_and_preserve_caller_check_state(self):
        project = self.project / "CMakeLists.txt"
        original = project.read_text()
        marker = f'include("{MODULE}")'
        flags = "-include unrelated_caller_check.h"
        project.write_text(
            original.replace(
                marker,
                f'set(CMAKE_REQUIRED_FLAGS "{flags}")\n'
                f'{marker}\n'
                f'if(NOT CMAKE_REQUIRED_FLAGS STREQUAL "{flags}")\n'
                '  message(FATAL_ERROR "Caller check state was changed")\n'
                'endif()',
            ),
            encoding="utf-8",
        )
        result = self.configure()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.backend(), "platform")

    def test_modern_backend_and_exact_bundle(self):
        unrelated = self.lib / "libWPEWebKit-2.0.so.8.0"
        unrelated.write_text("not the library selected by pkg-config")
        result = self.configure()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.backend(), "platform")
        bundle = (self.root / "build/bundle").read_text().split(";")
        self.assertIn(str(self.lib / "libWPEWebKit-2.0.so.1.0"), bundle)
        self.assertIn(str(self.lib / "libWPEWebKit-2.0.so.1"), bundle)
        self.assertNotIn(str(unrelated), bundle)

    def test_cmake_prefix_path_is_standard_sdk_input(self):
        env = {**self.env, "PKG_CONFIG_LIBDIR": str(self.empty)}
        result = self.configure(env=env, prefix=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.backend(), "platform")

    def test_platform_metadata_without_platform_api_uses_fdo(self):
        self.prepare_sdk(platform=False, fdo=True)
        result = self.configure()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.backend(), "fdo")
        bundle = (self.root / "build/bundle").read_text()
        self.assertIn("libWPEBackend-fdo-1.0.so.1.0", bundle)

    def test_legacy_abi_bundles_its_actual_library(self):
        self.prepare_sdk(platform=False, fdo=True)
        for module in ("wpe-webkit-2.0", "wpe-platform-2.0", "wpe-platform-headless-2.0"):
            (self.pc / f"{module}.pc").unlink()
        self.shared_library(
            "WPEWebKit-1.1",
            ["webkit_network_session_get_default", "webkit_web_view_get_theme_color"],
        )
        self.package("wpe-webkit-1.1", "WPEWebKit-1.1", "2.54.5")
        result = self.configure()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.backend(), "fdo")
        bundle = (self.root / "build/bundle").read_text()
        self.assertIn("libWPEWebKit-1.1.so.1.0", bundle)
        self.assertNotIn("libWPEWebKit-2.0", bundle)

    def test_broken_selected_headless_backend_does_not_fall_back(self):
        self.prepare_sdk(headless=False, fdo=True)
        self.reject("missing a required compile/link API")

    def test_unavailable_common_api_fails_without_building_plugin(self):
        self.prepare_sdk(theme=False)
        self.reject("missing a required compile/link API")

    def test_incompatible_first_abi_is_not_bypassed(self):
        self.prepare_sdk(version="2.48.0")
        self.package("wpe-webkit-1.1", "WPEWebKit-2.0", "2.54.5")
        self.reject("WPE WebKit 2.50.0 or newer is required")

    def test_switching_sdk_requires_fresh_build_directory(self):
        first = self.configure()
        self.assertEqual(first.returncode, 0, first.stderr)
        self.assertEqual(self.backend(), "platform")
        marker = self.root / "build/keep"
        marker.write_text("do not remove")
        same = self.configure()
        self.assertEqual(same.returncode, 0, same.stderr)
        self.prepare_sdk(platform=False, fdo=True)
        self.reject("WPE SDK selection changed")
        self.assertEqual(marker.read_text(), "do not remove")
        fresh = self.configure("fresh")
        self.assertEqual(fresh.returncode, 0, fresh.stderr)
        self.assertEqual(self.backend("fresh"), "fdo")

    def create_owned_sdk(self, **kwargs):
        info = platform.freedesktop_os_release()
        if (info.get("ID") != "ubuntu" or info.get("VERSION_ID") not in ("22.04", "24.04")
                or platform.machine() != "x86_64"):
            self.skipTest("Owned SDK fixture is for native Ubuntu 22.04/24.04 x86_64")
        self.sdk = (Path(self.env["XDG_DATA_HOME"]) / "flutter_inappwebview/wpe"
                    / f"ubuntu-{info['VERSION_ID']}/x86_64/2.54.5")
        self.lib = self.sdk / "lib"
        self.pc = self.lib / "pkgconfig"
        self.headers = self.sdk / "include/wpe"
        self.pc.mkdir(parents=True)
        (self.headers / "headless").mkdir(parents=True)
        self.prepare_sdk(**kwargs)
        return self.sdk

    def prepare_owned(self, build="prepare"):
        return subprocess.run(
            ["cmake", "-S", MODULE.parent / "prepare_wpe", "-B", self.root / build],
            env=self.env, capture_output=True, text=True)

    def test_owned_sdk_registered_then_found_in_new_configure(self):
        self.prepare_sdk(version="2.36.0")
        owned = self.create_owned_sdk()
        before = self.configure("before")
        self.assertNotEqual(before.returncode, 0)
        self.assertFalse((owned / "ready").exists())
        prepared = self.prepare_owned()
        self.assertEqual(prepared.returncode, 0, prepared.stderr)
        self.assertIn(str(owned), (owned / "ready").read_text())
        result = self.configure("managed")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(str(owned / "lib/libWPEWebKit-2.0.so.1.0"),
                      (self.root / "managed/bundle").read_text())
        self.env["PKG_CONFIG_LIBDIR"] = str(self.empty)
        absent = self.configure("absent")
        self.assertEqual(absent.returncode, 0, absent.stderr)

    def test_compatible_standard_sdk_still_has_priority(self):
        standard = self.sdk
        owned = self.create_owned_sdk()
        result = self.prepare_owned()
        self.assertEqual(result.returncode, 0, result.stderr)
        result = self.configure()
        self.assertEqual(result.returncode, 0, result.stderr)
        bundle = (self.root / "build/bundle").read_text()
        self.assertIn(str(standard / "lib/libWPEWebKit-2.0.so.1.0"), bundle)
        self.assertNotIn(str(owned), bundle)

    def test_failed_prepare_does_not_register(self):
        self.create_owned_sdk(theme=False)
        result = self.prepare_owned()
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((self.sdk / "ready").exists())

    def test_wrong_record_and_mixed_sdk_are_not_accepted(self):
        self.prepare_sdk(version="2.36.0")
        self.create_owned_sdk()
        prepared = self.prepare_owned()
        self.assertEqual(prepared.returncode, 0, prepared.stderr)
        record = self.sdk / "ready"
        valid = record.read_text()
        record.write_text("wrong")
        wrong = self.configure("wrong")
        self.assertNotEqual(wrong.returncode, 0)
        self.assertIn("record is invalid", wrong.stderr)
        record.write_text(valid)
        (self.pc / "wpe-1.0.pc").unlink()
        mixed = self.configure("mixed")
        self.assertNotEqual(mixed.returncode, 0)
        self.assertIn("outside its fixed prefix", mixed.stderr)

    def test_cross_configuration_never_selects_native_owned_sdk(self):
        self.env["PKG_CONFIG_LIBDIR"] = str(self.empty)
        self.create_owned_sdk()
        prepared = self.prepare_owned()
        self.assertEqual(prepared.returncode, 0, prepared.stderr)
        result = subprocess.run(
            ["cmake", "-S", self.project, "-B", self.root / "cross",
             "-DCMAKE_SYSTEM_NAME=Linux", "-DCMAKE_SYSTEM_PROCESSOR=aarch64"],
            env=self.env, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("WPE WebKit development files were not found", result.stderr)

    def test_invalid_visible_standard_metadata_does_not_select_owned_sdk(self):
        with (self.pc / "wpe-webkit-2.0.pc").open("a") as metadata:
            metadata.write("Requires: missing-fixture-package-xyz\n")
        self.create_owned_sdk()
        prepared = self.prepare_owned()
        self.assertEqual(prepared.returncode, 0, prepared.stderr)
        self.reject("Cannot determine the standard WPE SDK metadata")

    def test_unresolved_cmake_prefix_metadata_does_not_select_owned_sdk(self):
        standard_prefix = self.sdk
        with (self.pc / "wpe-webkit-2.0.pc").open("a") as metadata:
            metadata.write("Requires: missing-fixture-package-xyz\n")
        self.env["PKG_CONFIG_LIBDIR"] = str(self.empty)
        self.create_owned_sdk()
        prepared = self.prepare_owned()
        self.assertEqual(prepared.returncode, 0, prepared.stderr)
        for channel in ("cmake", "environment"):
            with self.subTest(channel=channel):
                env = self.env.copy()
                arguments = ["cmake", "-S", self.project, "-B", self.root / channel]
                if channel == "cmake":
                    arguments.append(f"-DCMAKE_PREFIX_PATH={standard_prefix}")
                else:
                    env["CMAKE_PREFIX_PATH"] = str(standard_prefix)
                result = subprocess.run(arguments, env=env, capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0, result.stdout)
                self.assertIn("Cannot determine the standard WPE SDK metadata", result.stderr)

    def test_compatible_but_broken_standard_never_falls_back(self):
        self.prepare_sdk(theme=False)
        self.create_owned_sdk()
        prepared = self.prepare_owned()
        self.assertEqual(prepared.returncode, 0, prepared.stderr)
        self.reject("missing a required compile/link API")

    def test_missing_sdk_reports_preparation_required(self):
        result = self.configure(env={**self.env, "PKG_CONFIG_LIBDIR": str(self.empty)})
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("WPE WebKit development files were not found", result.stderr)


if __name__ == "__main__":
    unittest.main()
