cmake_minimum_required(VERSION 3.10)
project(check_wpe LANGUAGES CXX)

# Setup and the plugin must compile and link against the same SDK. This probe
# only writes its result to the build directory, including for read-only SDKs.
include("../WpeSdk.cmake")
file(WRITE "${CMAKE_BINARY_DIR}/selection"
  "${INAPPWEBVIEW_WPE_PC_WEBKIT_MODULE_NAME}\n${INAPPWEBVIEW_WPE_PC_WEBKIT_VERSION}\n${INAPPWEBVIEW_WPE_PC_WEBKIT_LIBDIR}\n")
