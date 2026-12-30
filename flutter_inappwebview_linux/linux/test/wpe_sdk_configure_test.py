"""Offline configure/link tests for the Linux plugin's WPE SDK contract."""

import os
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
            'file(WRITE "${CMAKE_BINARY_DIR}/bundle" "${INAPPWEBVIEW_WPE_BUNDLE}")\n',
            encoding="utf-8",
        )
        self.env = {**os.environ, "PKG_CONFIG_PATH": "", "PKG_CONFIG_LIBDIR": str(self.pc)}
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
        self.reject("WPE WebKit 2.50 or newer is required")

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

    def test_missing_sdk_reports_preparation_required(self):
        result = self.configure(env={**self.env, "PKG_CONFIG_LIBDIR": str(self.empty)})
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("WPE WebKit development files were not found", result.stderr)


if __name__ == "__main__":
    unittest.main()
