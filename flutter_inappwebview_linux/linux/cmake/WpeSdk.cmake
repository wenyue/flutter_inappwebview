# Native WPE discovery, compile/link checks and the bundle must agree on
# exactly the same pkg-config targets. This module never prepares a host SDK.
find_package(PkgConfig REQUIRED)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_LIST_DIR}/wpe-requirements")
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/wpe-requirements" wpe_modules)
list(GET wpe_modules 0 wpe_minimum)
list(REMOVE_AT wpe_modules 0)

# FindPkgConfig and CheckCXXSourceCompiles cache results across configurations.
# Only refresh this plugin's own names, never a consumer's build state.
get_cmake_property(wpe_cache CACHE_VARIABLES)
foreach(key IN LISTS wpe_cache)
  if(key MATCHES "^(INAPPWEBVIEW_WPE_PC_|__pkg_config_(checked|arguments)_INAPPWEBVIEW_WPE_PC_|pkgcfg_lib_INAPPWEBVIEW_WPE_PC_)")
    unset(${key} CACHE)
  endif()
endforeach()

function(inappwebview_wpe_link result source)
  include(CheckCXXSourceCompiles)
  include(CMakePushCheckState)
  cmake_push_check_state(RESET)
  set(CMAKE_REQUIRED_LIBRARIES ${ARGN})
  set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
  unset(${result} CACHE)
  unset(${result})
  check_cxx_source_compiles("${source}" "${result}")
  cmake_pop_check_state()
  set(${result} "${${result}}" PARENT_SCOPE)
  unset(${result} CACHE)
endfunction()

# Probe standard package metadata without creating any imported targets.
# An already compatible selection must pass its own checks; no fallback on a
# compile/link failure. Only an absent or clearly old SDK can use the local one.
include("${CMAKE_CURRENT_LIST_DIR}/ManagedWpeSdk.cmake")
set(inappwebview_owned_prefix "")
if(FLUTTER_INAPPWEBVIEW_WPE_PREFIX)
  set(inappwebview_owned_prefix "${FLUTTER_INAPPWEBVIEW_WPE_PREFIX}")
  get_filename_component(resolved "${inappwebview_owned_prefix}" REALPATH)
  if(NOT IS_ABSOLUTE "${inappwebview_owned_prefix}" OR NOT IS_DIRECTORY "${resolved}" OR
     NOT resolved STREQUAL inappwebview_owned_prefix OR resolved STREQUAL "/" OR
     resolved MATCHES "[;:\r\n]")
    message(FATAL_ERROR "Invalid WPE SDK prefix: ${inappwebview_owned_prefix}")
  endif()
elseif(NOT inappwebview_prepare_owned_sdk)
  pkg_search_module(INAPPWEBVIEW_WPE_PC_CANDIDATE QUIET
    ${wpe_modules})
  if(NOT INAPPWEBVIEW_WPE_PC_CANDIDATE_FOUND)
    # FindPkgConfig also searches directories under these CMake prefixes.
    # Its effective expanded path is not a public API (including CMake 3.10).
    # Do not treat a failed lookup in that broader context as absence based
    # on a narrower pkg-config enumeration. Leave explicit search inputs
    # intact and ask for a resolvable standard SDK instead.
    if(NOT DEFINED PKG_CONFIG_USE_CMAKE_PREFIX_PATH OR PKG_CONFIG_USE_CMAKE_PREFIX_PATH)
      foreach(prefix_var CMAKE_PREFIX_PATH CMAKE_FRAMEWORK_PATH CMAKE_APPBUNDLE_PATH)
        if(NOT "${${prefix_var}}" STREQUAL "" OR NOT "$ENV{${prefix_var}}" STREQUAL "")
          message(FATAL_ERROR "Cannot determine the standard WPE SDK metadata with explicit CMake search prefixes. See WPE_BACKEND.md.")
        endif()
      endforeach()
    endif()
    execute_process(COMMAND "${PKG_CONFIG_EXECUTABLE}" ${PKG_CONFIG_ARGN} --list-all
      RESULT_VARIABLE list_result OUTPUT_VARIABLE visible_modules ERROR_VARIABLE list_error)
    if(NOT list_result EQUAL 0 OR list_error)
      message(FATAL_ERROR "Cannot enumerate standard pkg-config modules. See WPE_BACKEND.md.")
    endif()
    foreach(module IN LISTS wpe_modules)
      string(REPLACE "." "[.]" module_pattern "${module}")
      if(visible_modules MATCHES "(^|\n)${module_pattern}[ \t]")
        message(FATAL_ERROR "Cannot determine the standard WPE SDK metadata. See WPE_BACKEND.md.")
      endif()
    endforeach()
  endif()
  if(INAPPWEBVIEW_WPE_PC_CANDIDATE_FOUND AND
     NOT INAPPWEBVIEW_WPE_PC_CANDIDATE_VERSION MATCHES "^[0-9]+[.][0-9]+([.][0-9]+)*$")
    message(FATAL_ERROR "Cannot determine the standard WPE SDK version. See WPE_BACKEND.md.")
  endif()
endif()
if(NOT DEFINED FLUTTER_INAPPWEBVIEW_WPE_PREFIX AND
   (inappwebview_prepare_owned_sdk OR
   NOT INAPPWEBVIEW_WPE_PC_CANDIDATE_FOUND OR
   INAPPWEBVIEW_WPE_PC_CANDIDATE_VERSION VERSION_LESS "${wpe_minimum}"))
  inappwebview_managed_prefix(candidate_prefix)
  if(candidate_prefix)
    inappwebview_managed_record(expected_record "${candidate_prefix}")
    set(record "${candidate_prefix}/ready")
    if(inappwebview_prepare_owned_sdk)
      set(inappwebview_owned_prefix "${candidate_prefix}")
    elseif(EXISTS "${record}")
      set(inappwebview_owned_prefix "${candidate_prefix}")
      inappwebview_managed_contains("${record}")
      file(READ "${record}" actual_record LIMIT 2048)
      if(NOT actual_record STREQUAL expected_record)
        message(FATAL_ERROR "Prepared WPE SDK record is invalid. See WPE_BACKEND.md.")
      endif()
    endif()
  endif()
  if(inappwebview_prepare_owned_sdk AND NOT inappwebview_owned_prefix)
    message(FATAL_ERROR "Local WPE SDK preparation supports native Ubuntu 22.04/24.04 x86_64 only.")
  endif()
endif()

if(inappwebview_owned_prefix)
  set(wpe_pc_path_defined OFF)
  if(DEFINED ENV{PKG_CONFIG_PATH})
    set(wpe_pc_path_defined ON)
  endif()
  set(wpe_original_pc_path "$ENV{PKG_CONFIG_PATH}")
  set(wpe_pc_dirs "")
  foreach(subdir lib lib/x86_64-linux-gnu lib64)
    set(pcdir "${inappwebview_owned_prefix}/${subdir}/pkgconfig")
    if(IS_DIRECTORY "${pcdir}")
      inappwebview_managed_contains("${pcdir}")
      list(APPEND wpe_pc_dirs "${pcdir}")
    endif()
  endforeach()
  if(NOT wpe_pc_dirs)
    message(FATAL_ERROR "No pkg-config directory in WPE SDK prefix ${inappwebview_owned_prefix}.")
  endif()
  string(REPLACE ";" ":" wpe_pc_path "${wpe_pc_dirs}")
  if(NOT wpe_original_pc_path STREQUAL "")
    string(APPEND wpe_pc_path ":${wpe_original_pc_path}")
  endif()
  set(ENV{PKG_CONFIG_PATH} "${wpe_pc_path}")
endif()

# Do not choose an older ABI just because the first visible SDK is unusable:
# that would disagree with what the linked consumers see through pkg-config.
if(inappwebview_owned_prefix)
  # An explicit SDK may use a legacy ABI. Never choose another installation.
  set(candidate_modules "")
  foreach(module IN LISTS wpe_modules)
    foreach(pcdir IN LISTS wpe_pc_dirs)
      if(EXISTS "${pcdir}/${module}.pc")
        list(APPEND candidate_modules "${module}")
        break()
      endif()
    endforeach()
  endforeach()
  if(NOT candidate_modules)
    message(FATAL_ERROR "No WPE WebKit development files in the selected prefix.")
  endif()
  pkg_search_module(INAPPWEBVIEW_WPE_PC_WEBKIT QUIET IMPORTED_TARGET ${candidate_modules})
else()
  pkg_search_module(INAPPWEBVIEW_WPE_PC_WEBKIT QUIET IMPORTED_TARGET
    ${wpe_modules})
endif()
if(NOT INAPPWEBVIEW_WPE_PC_WEBKIT_FOUND)
  message(FATAL_ERROR "WPE WebKit development files were not found. See WPE_BACKEND.md for compatible SDK preparation.")
endif()
# get_theme_color is used by the plugin and requires WPE WebKit 2.50.
if(INAPPWEBVIEW_WPE_PC_WEBKIT_VERSION VERSION_LESS "${wpe_minimum}")
  message(FATAL_ERROR "WPE WebKit ${wpe_minimum} or newer is required (found ${INAPPWEBVIEW_WPE_PC_WEBKIT_VERSION}). See WPE_BACKEND.md.")
endif()

if(inappwebview_owned_prefix)
  # The versioned source preparation is specifically WPE 2.54.5 ABI 2.0.
  if(NOT FLUTTER_INAPPWEBVIEW_WPE_PREFIX AND (NOT INAPPWEBVIEW_WPE_PC_WEBKIT_VERSION VERSION_EQUAL "2.54.5" OR
      NOT INAPPWEBVIEW_WPE_PC_WEBKIT_MODULE_NAME STREQUAL "wpe-webkit-2.0"))
    message(FATAL_ERROR "Prepared WPE SDK must provide WPE WebKit 2.54.5 ABI 2.0.")
  endif()
  inappwebview_managed_package("${INAPPWEBVIEW_WPE_PC_WEBKIT_MODULE_NAME}")
endif()

pkg_check_modules(INAPPWEBVIEW_WPE_PC_LIBWPE REQUIRED IMPORTED_TARGET wpe-1.0)
if(inappwebview_owned_prefix)
  inappwebview_managed_package(wpe-1.0)
endif()
set(INAPPWEBVIEW_WPE_TARGETS PkgConfig::INAPPWEBVIEW_WPE_PC_WEBKIT
  PkgConfig::INAPPWEBVIEW_WPE_PC_LIBWPE)
set(INAPPWEBVIEW_WPE_COMMON_PROBE [=[
#include <wpe/webkit.h>
#include <wpe/wpe.h>
void check_webkit(WebKitWebView* view, WebKitColor* color) {
  webkit_network_session_get_default();
  webkit_web_view_get_theme_color(view, color);
  wpe_loader_init("link-check-only");
}
]=])

# Prefer WPEPlatform only when the API is really available. Failure of
# another required symbol after backend selection is a broken SDK, not FDO.
pkg_check_modules(INAPPWEBVIEW_WPE_PC_PLATFORM QUIET IMPORTED_TARGET wpe-platform-2.0)
pkg_check_modules(INAPPWEBVIEW_WPE_PC_HEADLESS QUIET IMPORTED_TARGET wpe-platform-headless-2.0)
set(HAVE_WPE_PLATFORM OFF)
set(HAVE_WPE_FDO OFF)
if(INAPPWEBVIEW_WPE_PC_PLATFORM_FOUND AND INAPPWEBVIEW_WPE_PC_HEADLESS_FOUND)
  inappwebview_wpe_link(INAPPWEBVIEW_WPE_PLATFORM_API [=[
#include <wpe/webkit.h>
int main() { webkit_web_view_get_wpe_view(nullptr); }
]=] PkgConfig::INAPPWEBVIEW_WPE_PC_WEBKIT PkgConfig::INAPPWEBVIEW_WPE_PC_PLATFORM)
  if(INAPPWEBVIEW_WPE_PLATFORM_API)
    if(inappwebview_owned_prefix)
      inappwebview_managed_package(wpe-platform-2.0)
      inappwebview_managed_package(wpe-platform-headless-2.0)
    endif()
    set(HAVE_WPE_PLATFORM ON)
    list(APPEND INAPPWEBVIEW_WPE_TARGETS PkgConfig::INAPPWEBVIEW_WPE_PC_PLATFORM
      PkgConfig::INAPPWEBVIEW_WPE_PC_HEADLESS)
    string(APPEND INAPPWEBVIEW_WPE_COMMON_PROBE [=[
#include <wpe/wpe-platform.h>
#include <wpe/headless/wpe-headless.h>
int main() {
  check_webkit(nullptr, nullptr);
  webkit_web_view_get_wpe_view(nullptr);
  wpe_display_headless_new();
}
]=])
  endif()
endif()

if(NOT HAVE_WPE_PLATFORM)
  pkg_check_modules(INAPPWEBVIEW_WPE_PC_FDO QUIET IMPORTED_TARGET wpebackend-fdo-1.0)
  if(NOT INAPPWEBVIEW_WPE_PC_FDO_FOUND)
    message(FATAL_ERROR "Neither compatible WPEPlatform/headless nor WPEBackend-FDO was found. See WPE_BACKEND.md.")
  endif()
  if(inappwebview_owned_prefix)
    inappwebview_managed_package(wpebackend-fdo-1.0)
  endif()
  set(HAVE_WPE_FDO ON)
  list(APPEND INAPPWEBVIEW_WPE_TARGETS PkgConfig::INAPPWEBVIEW_WPE_PC_FDO)
  string(APPEND INAPPWEBVIEW_WPE_COMMON_PROBE [=[
#include <wpe/fdo.h>
int main() {
  check_webkit(nullptr, nullptr);
  wpe_view_backend_exportable_fdo_get_view_backend(nullptr);
}
]=])
endif()

inappwebview_wpe_link(INAPPWEBVIEW_WPE_SELECTED_API
  "${INAPPWEBVIEW_WPE_COMMON_PROBE}" ${INAPPWEBVIEW_WPE_TARGETS})
if(NOT INAPPWEBVIEW_WPE_SELECTED_API)
  message(FATAL_ERROR "The selected WPE WebKit backend is missing a required compile/link API. See WPE_BACKEND.md.")
endif()

# The optional extension must match the WebKit release, as before.
set(INAPPWEBVIEW_WPE_EXTENSION OFF)
if(HAVE_WPE_PLATFORM)
  pkg_check_modules(INAPPWEBVIEW_WPE_PC_EXTENSION QUIET IMPORTED_TARGET
    "wpe-web-process-extension-2.0>=${wpe_minimum}")
  if(INAPPWEBVIEW_WPE_PC_EXTENSION_FOUND AND
     INAPPWEBVIEW_WPE_PC_EXTENSION_VERSION VERSION_EQUAL INAPPWEBVIEW_WPE_PC_WEBKIT_VERSION)
    if(inappwebview_owned_prefix)
      inappwebview_managed_package(wpe-web-process-extension-2.0)
      get_target_property(extension_libraries PkgConfig::INAPPWEBVIEW_WPE_PC_EXTENSION INTERFACE_LINK_LIBRARIES)
      foreach(library IN LISTS extension_libraries)
        get_filename_component(name "${library}" NAME)
        if(name MATCHES "^(-l|lib)?(WPE|wpe)")
          inappwebview_managed_contains("${library}")
        endif()
      endforeach()
    endif()
    set(INAPPWEBVIEW_WPE_EXTENSION ON)
  endif()
endif()

# Export the same WPE libraries the actual targets link, never a globbed
# substitute from /usr/lib. Include their existing aliases for the bundle.
set(INAPPWEBVIEW_WPE_BUNDLE)
set(INAPPWEBVIEW_WPE_LIBRARY_DIRS)
set(wpe_identity "${INAPPWEBVIEW_WPE_PC_WEBKIT_VERSION};${INAPPWEBVIEW_WPE_TARGETS}")
foreach(target IN LISTS INAPPWEBVIEW_WPE_TARGETS)
  get_target_property(libraries "${target}" INTERFACE_LINK_LIBRARIES)
  get_target_property(headers "${target}" INTERFACE_INCLUDE_DIRECTORIES)
  get_target_property(flags "${target}" INTERFACE_COMPILE_OPTIONS)
  string(APPEND wpe_identity "|${target}|${libraries}|${headers}|${flags}")
  foreach(library IN LISTS libraries)
    get_filename_component(name "${library}" NAME)
    if(name MATCHES "^lib(WPE|wpe).*[.]so([.].*)?$")
      if(NOT IS_ABSOLUTE "${library}" OR NOT EXISTS "${library}")
        message(FATAL_ERROR "Unable to bundle the exact WPE library selected by ${target}.")
      endif()
      if(inappwebview_owned_prefix)
        inappwebview_managed_contains("${library}")
      endif()
      get_filename_component(real "${library}" REALPATH)
      get_filename_component(dir "${library}" DIRECTORY)
      list(APPEND INAPPWEBVIEW_WPE_LIBRARY_DIRS "${dir}")
      string(REGEX REPLACE "[.]so([.].*)?$" ".so" link_name "${name}")
      # Reject two resolutions of the same WPE library rather than bundle
      # whichever path happens to be scanned first.
      string(MAKE_C_IDENTIFIER "${link_name}" identity_key)
      if(DEFINED wpe_library_${identity_key} AND
         NOT wpe_library_${identity_key} STREQUAL real)
        message(FATAL_ERROR "The selected WPE targets disagree on ${link_name}.")
      endif()
      set(wpe_library_${identity_key} "${real}")
      if(FLUTTER_INAPPWEBVIEW_WPE_PREFIX)
        # A fixed-prefix deployment supplies the complete runtime there.
        continue()
      endif()
      list(APPEND INAPPWEBVIEW_WPE_BUNDLE "${real}")
      file(GLOB aliases "${dir}/${link_name}*")
      foreach(alias IN LISTS aliases)
        if(EXISTS "${alias}" AND NOT IS_DIRECTORY "${alias}")
          get_filename_component(alias_real "${alias}" REALPATH)
          if(alias_real STREQUAL real)
            list(APPEND INAPPWEBVIEW_WPE_BUNDLE "${alias}")
          endif()
        endif()
      endforeach()
    elseif(name MATCHES "^(-l|lib)?(WPE|wpe)")
      message(FATAL_ERROR "The WPE library selected by ${target} is not an absolute shared library: ${library}")
    endif()
  endforeach()
endforeach()
list(REMOVE_DUPLICATES INAPPWEBVIEW_WPE_LIBRARY_DIRS)
list(REMOVE_DUPLICATES INAPPWEBVIEW_WPE_BUNDLE)
if(NOT INAPPWEBVIEW_WPE_LIBRARY_DIRS)
  message(FATAL_ERROR "The selected WPE targets do not identify any shared libraries.")
endif()

if(INAPPWEBVIEW_WPE_EXTENSION)
  get_target_property(extension_libraries PkgConfig::INAPPWEBVIEW_WPE_PC_EXTENSION INTERFACE_LINK_LIBRARIES)
  get_target_property(extension_headers PkgConfig::INAPPWEBVIEW_WPE_PC_EXTENSION INTERFACE_INCLUDE_DIRECTORIES)
  string(APPEND wpe_identity "|extension|${extension_libraries}|${extension_headers}")
endif()
if(FLUTTER_INAPPWEBVIEW_WPE_PREFIX)
  string(APPEND wpe_identity "|fixed-prefix=${FLUTTER_INAPPWEBVIEW_WPE_PREFIX}")
endif()
string(SHA256 wpe_selection "${wpe_identity};${CMAKE_CXX_COMPILER}")
# Selection changes can leave a previously bundled runtime in place. Keep
# that build untouched and require a fresh build directory instead.
if(DEFINED FLUTTER_INAPPWEBVIEW_WPE_SELECTION AND
   NOT FLUTTER_INAPPWEBVIEW_WPE_SELECTION STREQUAL wpe_selection)
  message(FATAL_ERROR "WPE SDK selection changed. Configure in a fresh build directory; existing build files were preserved.")
endif()
set(FLUTTER_INAPPWEBVIEW_WPE_SELECTION "${wpe_selection}" CACHE INTERNAL
  "Verified WPE selection for this build")
if(HAVE_WPE_PLATFORM)
  set(wpe_backend "WPEPlatform")
else()
  set(wpe_backend "WPEBackend-FDO")
endif()
message(STATUS "flutter_inappwebview_linux: WPE WebKit ${INAPPWEBVIEW_WPE_PC_WEBKIT_VERSION} (${wpe_backend})")

if(inappwebview_owned_prefix)
  if(wpe_pc_path_defined)
    set(ENV{PKG_CONFIG_PATH} "${wpe_original_pc_path}")
  else()
    unset(ENV{PKG_CONFIG_PATH})
  endif()
endif()
