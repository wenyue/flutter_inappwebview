# The Flutter tooling requires that developers have CMake 3.10 or later
# installed. You should not increase this version, as doing so will cause
# the plugin to fail to compile for some customers of the plugin.
cmake_minimum_required(VERSION 3.10)

# Project-level configuration.
set(PROJECT_NAME "flutter_inappwebview_linux")
project(${PROJECT_NAME} LANGUAGES CXX C)

# This value is used when generating builds using this plugin, so it must
# not be changed.
set(PLUGIN_NAME "flutter_inappwebview_linux_plugin")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# nlohmann/json version for JSON parsing
set(NLOHMANN_JSON_VERSION "3.11.3")

# === WPE WebKit Backend ===
# This plugin uses WPE WebKit for offscreen web rendering.
# WPE WebKit is designed for embedded systems and provides excellent offscreen
# rendering performance through DMA-BUF buffer sharing.
#
# Dual API Support:
#   - WPEPlatform API (wpe-platform-2.0): NEW default API for WPE WebKit 2.40+
#   - WPEBackend-FDO (wpebackend-fdo-1.0): Legacy fallback for older systems
#
# Required packages:
#   - wpe-webkit-2.0 (or wpe-webkit-1.1 on older systems)
#   - wpe-platform-2.0 (preferred) OR wpebackend-fdo-1.0 (fallback)
#   - libwpe-1.0
#
# See WPE_BACKEND.md for installation instructions.

find_package(PkgConfig REQUIRED)

# Always require epoxy for OpenGL support
pkg_check_modules(EPOXY REQUIRED IMPORTED_TARGET epoxy)

# GTK is still needed for GDK (display access, event handling)
pkg_check_modules(GTK REQUIRED IMPORTED_TARGET gtk+-3.0)

# Keep native discovery and linking in the plugin, not in applications.
include("cmake/WpeSdk.cmake")
if(HAVE_WPE_PLATFORM)
  add_definitions(-DHAVE_WPE_PLATFORM=1)
else()
  add_definitions(-DHAVE_WPE_BACKEND_LEGACY=1)
endif()

# Check for libsecret for secure credential storage
pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)
message(STATUS "flutter_inappwebview_linux: Found libsecret-1 (${LIBSECRET_VERSION})")

# Find wayland-server for SHM buffer handling
pkg_check_modules(WAYLAND_SERVER REQUIRED IMPORTED_TARGET wayland-server)

# Enable SIMD optimizations for color conversion
# These flags enable NEON on ARM64 and SSE/SSSE3 on x86_64
include(CheckCXXCompilerFlag)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
  # ARM64: NEON is always available
  message(STATUS "flutter_inappwebview_linux: ARM64 detected, NEON enabled")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
  # x86_64: Check for SSSE3 support
  check_cxx_compiler_flag("-mssse3" COMPILER_SUPPORTS_SSSE3)
  if(COMPILER_SUPPORTS_SSSE3)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -mssse3")
    message(STATUS "flutter_inappwebview_linux: x86_64 with SSSE3 enabled")
  else()
    check_cxx_compiler_flag("-msse2" COMPILER_SUPPORTS_SSE2)
    if(COMPILER_SUPPORTS_SSE2)
      set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -msse2")
      message(STATUS "flutter_inappwebview_linux: x86_64 with SSE2 enabled")
    endif()
  endif()
endif()

# === nlohmann/json dependency for JSON parsing ===
include(FetchContent)
FetchContent_Declare(
  nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v${NLOHMANN_JSON_VERSION}/json.tar.xz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
# Don't build tests/examples
set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(nlohmann_json)
# Suppress deprecated literal operator warnings from nlohmann_json
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-deprecated-literal-operator")
message(STATUS "flutter_inappwebview_linux: nlohmann/json ${NLOHMANN_JSON_VERSION} configured")

# Plugin source files
list(APPEND PLUGIN_SOURCES
  "flutter_inappwebview_linux_plugin.cc"
  "plugin_instance.cc"
  "cookie_manager.cc"
  "credential_database.cc"
  "proxy_manager.cc"
  "utils/software_rendering.cc"
  "web_storage_manager.cc"
  "webview_environment.cc"
  "static_document/static_document.cc"
  "content_blocker/content_blocker_handler.cc"
  "find_interaction/find_interaction_controller.cc"
  "find_interaction/find_interaction_channel_delegate.cc"
  "headless_in_app_webview/headless_in_app_webview.cc"
  "headless_in_app_webview/headless_in_app_webview_manager.cc"
  "headless_in_app_webview/headless_webview_channel_delegate.cc"
  "in_app_browser/in_app_browser.cc"
  "in_app_browser/in_app_browser_channel_delegate.cc"
  "in_app_browser/in_app_browser_manager.cc"
  "in_app_browser/in_app_browser_settings.cc"
  "in_app_webview/in_app_webview_manager.cc"
  "in_app_webview/custom_platform_view.cc"
  "in_app_webview/inappwebview_texture.cc"
  "in_app_webview/inappwebview_egl_texture.cc"
  "in_app_webview/in_app_webview.cc"
  "in_app_webview/in_app_webview_settings.cc"
  "in_app_webview/user_content_controller.cc"
  "in_app_webview/webview_channel_delegate.cc"
  "types/channel_delegate.cc"
  "types/client_cert_challenge.cc"
  "types/client_cert_response.cc"
  "types/content_world.cc"
  "types/context_menu_popup.cc"
  "types/create_window_action.cc"
  "types/custom_scheme_response.cc"
  "types/download_start_request.cc"
  "types/download_start_response.cc"
  "types/find_session.cc"
  "types/http_auth_response.cc"
  "types/http_authentication_challenge.cc"
  "types/javascript_handler_function_data.cc"
  "types/js_alert_request.cc"
  "types/js_alert_response.cc"
  "types/js_before_unload_response.cc"
  "types/js_confirm_request.cc"
  "types/js_confirm_response.cc"
  "types/js_prompt_request.cc"
  "types/js_prompt_response.cc"
  "types/hit_test_result.cc"
  "types/navigation_action.cc"
  "types/option_menu_popup.cc"
  "types/permission_request.cc"
  "types/permission_response.cc"
  "types/plugin_script.cc"
  "types/server_trust_auth_response.cc"
  "types/server_trust_challenge.cc"
  "types/show_file_chooser_response.cc"
  "types/ssl_certificate.cc"
  "types/url_credential.cc"
  "types/url_protection_space.cc"
  "types/url_request.cc"
  "types/user_script.cc"
  "types/web_resource_error.cc"
  "types/web_resource_request.cc"
  "types/web_resource_response.cc"
  "types/web_view_transport.cc"
  "web_message/web_message_channel.cc"
  "web_message/web_message_listener.cc"
  "web_message/web_message_listener_channel_delegate.cc"
)

# Define the plugin library target. Its name must not be changed (see comment
# on PLUGIN_NAME above).
add_library(${PLUGIN_NAME} SHARED
  ${PLUGIN_SOURCES}
)

# Apply a standard set of build settings that are configured in the
# application-level CMakeLists.txt. This can be removed for plugins that want
# full control over build settings.
apply_standard_settings(${PLUGIN_NAME})

# Symbols are hidden by default to reduce the chance of accidental conflicts
# between plugins. This should not be removed; any symbols that should be
# exported should be explicitly exported with the FLUTTER_PLUGIN_EXPORT macro.
set_target_properties(${PLUGIN_NAME} PROPERTIES
  CXX_VISIBILITY_PRESET hidden)
target_compile_definitions(${PLUGIN_NAME} PRIVATE FLUTTER_PLUGIN_IMPL)

# A fixed-prefix deployment installs the whole runtime there, including
# WebKit's subprocesses. Avoid a second copy of its libraries in Flutter.
set(wpe_runtime_path "$ORIGIN")
set(wpe_extension_path "$ORIGIN/..")
if(FLUTTER_INAPPWEBVIEW_WPE_PREFIX)
  set(wpe_runtime_path "${INAPPWEBVIEW_WPE_LIBRARY_DIRS}")
  set(wpe_extension_path "${wpe_runtime_path}")
endif()
set_target_properties(${PLUGIN_NAME} PROPERTIES
  INSTALL_RPATH "${wpe_runtime_path}"
  BUILD_WITH_INSTALL_RPATH TRUE)

# The runner links before Flutter copies bundled libraries into place.
foreach(dir IN LISTS INAPPWEBVIEW_WPE_LIBRARY_DIRS)
  set_property(TARGET ${PLUGIN_NAME} APPEND PROPERTY INTERFACE_LINK_OPTIONS
    "LINKER:-rpath-link,${dir}")
endforeach()

# Source include directories and library dependencies
target_include_directories(${PLUGIN_NAME} INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_include_directories(${PLUGIN_NAME} PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  ${EPOXY_INCLUDE_DIRS}
  ${INAPPWEBVIEW_WPE_PC_WEBKIT_INCLUDE_DIRS})

target_link_libraries(${PLUGIN_NAME} PRIVATE flutter)
target_link_libraries(${PLUGIN_NAME} PRIVATE PkgConfig::GTK)
target_link_libraries(${PLUGIN_NAME} PRIVATE PkgConfig::EPOXY)
target_link_libraries(${PLUGIN_NAME} PRIVATE nlohmann_json::nlohmann_json)
target_link_libraries(${PLUGIN_NAME} PRIVATE ${INAPPWEBVIEW_WPE_TARGETS})
target_link_libraries(${PLUGIN_NAME} PRIVATE PkgConfig::WAYLAND_SERVER)
target_link_libraries(${PLUGIN_NAME} PRIVATE PkgConfig::LIBSECRET)

# Web-process extensions must live in a dedicated, app-owned directory. WPE
# loads every module there, so never point it at the bundle's general lib/.
if(INAPPWEBVIEW_WPE_EXTENSION)
  add_library(flutter_inappwebview_static_document MODULE
    static_document/web_process_extension.cc)
  target_link_libraries(flutter_inappwebview_static_document PRIVATE PkgConfig::INAPPWEBVIEW_WPE_PC_EXTENSION)
  set_target_properties(flutter_inappwebview_static_document PROPERTIES
    OUTPUT_NAME static_document CXX_VISIBILITY_PRESET hidden INSTALL_RPATH "${wpe_extension_path}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/lib/flutter_inappwebview_static_document")
  add_dependencies(${PLUGIN_NAME} flutter_inappwebview_static_document)
  target_compile_definitions(${PLUGIN_NAME} PRIVATE HAVE_WPE_STATIC_DOCUMENT=1)
  install(TARGETS flutter_inappwebview_static_document
    LIBRARY DESTINATION lib/flutter_inappwebview_static_document COMPONENT Runtime)
endif()

# The native SDK module exports the actual selected runtime libraries.
set(flutter_inappwebview_linux_bundled_libraries
  ${INAPPWEBVIEW_WPE_BUNDLE}
  PARENT_SCOPE
)
set(FLUTTER_INAPPWEBVIEW_WPE_LIBS ${INAPPWEBVIEW_WPE_BUNDLE} CACHE INTERNAL "WPE libraries to bundle")

# === Tests ===
# These unit tests can be run from a terminal after building the example.

# Only enable test builds when building the example (which sets this variable)
# so that plugin clients aren't building the tests.
if (${include_${PROJECT_NAME}_tests})
if(${CMAKE_VERSION} VERSION_LESS "3.11.0")
message("Unit tests require CMake 3.11.0 or later")
else()
set(TEST_RUNNER "${PROJECT_NAME}_test")
enable_testing()

if(TARGET flutter_inappwebview_static_document)
  add_executable(static_document_test
    test/static_document_test.cc static_document/static_document.cc)
  target_compile_definitions(static_document_test PRIVATE HAVE_WPE_STATIC_DOCUMENT=1)
  target_include_directories(static_document_test PRIVATE static_document)
  target_link_libraries(static_document_test PRIVATE ${INAPPWEBVIEW_WPE_TARGETS})
  add_dependencies(static_document_test flutter_inappwebview_static_document)
  add_test(NAME static_document_test COMMAND static_document_test)
endif()

# Add the Google Test dependency.
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/release-1.11.0.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
# Prevent overriding the parent project's compiler/linker settings
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
# Disable install commands for gtest so it doesn't end up in the bundle.
set(INSTALL_GTEST OFF CACHE BOOL "Disable installation of googletest" FORCE)

FetchContent_MakeAvailable(googletest)

# The plugin's exported API is not very useful for unit testing, so build the
# sources directly into the test binary rather than using the shared library.
add_executable(${TEST_RUNNER}
  test/flutter_inappwebview_linux_plugin_test.cc
  ${PLUGIN_SOURCES}
)
apply_standard_settings(${TEST_RUNNER})
target_include_directories(${TEST_RUNNER} PRIVATE 
  "${CMAKE_CURRENT_SOURCE_DIR}" 
  ${EPOXY_INCLUDE_DIRS}
  ${INAPPWEBVIEW_WPE_PC_WEBKIT_INCLUDE_DIRS})
target_link_libraries(${TEST_RUNNER} PRIVATE flutter)
target_link_libraries(${TEST_RUNNER} PRIVATE PkgConfig::GTK)
target_link_libraries(${TEST_RUNNER} PRIVATE PkgConfig::EPOXY)
target_link_libraries(${TEST_RUNNER} PRIVATE nlohmann_json::nlohmann_json)
target_link_libraries(${TEST_RUNNER} PRIVATE ${INAPPWEBVIEW_WPE_TARGETS})
target_link_libraries(${TEST_RUNNER} PRIVATE PkgConfig::WAYLAND_SERVER)
target_link_libraries(${TEST_RUNNER} PRIVATE PkgConfig::LIBSECRET)
target_link_libraries(${TEST_RUNNER} PRIVATE gtest_main gmock)

# Enable automatic test discovery.
include(GoogleTest)
gtest_discover_tests(${TEST_RUNNER})

endif()  # CMake version check
endif()  # include_${PROJECT_NAME}_tests
