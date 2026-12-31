cmake_minimum_required(VERSION 3.10)
file(REMOVE "${CMAKE_BINARY_DIR}/selection" "${CMAKE_BINARY_DIR}/missing-sdk")
project(check_wpe LANGUAGES CXX)

# Setup and the plugin must compile and link against the same SDK. This probe
# only writes its result to the build directory, including for read-only SDKs.
set(inappwebview_wpe_probe ON)
include("../WpeSdk.cmake")
if(NOT wpe_prefix)
  set(wpe_prefix system)
endif()
file(WRITE "${CMAKE_BINARY_DIR}/selection"
  "${selected_module}\n${INAPPWEBVIEW_WPE_PC_WEBKIT_VERSION}\n${INAPPWEBVIEW_WPE_PC_WEBKIT_LIBDIR}\n${wpe_prefix}\n")
