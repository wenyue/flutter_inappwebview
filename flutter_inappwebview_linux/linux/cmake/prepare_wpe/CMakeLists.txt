cmake_minimum_required(VERSION 3.10)
project(prepare_wpe LANGUAGES CXX)

# Explicit developer action. The fixed prefix and its actual SDK must already
# exist. This configures link probes only, and never builds/downloads an SDK.
if(DEFINED FLUTTER_INAPPWEBVIEW_WPE_PREFIX)
  message(FATAL_ERROR "prepare_wpe does not accept FLUTTER_INAPPWEBVIEW_WPE_PREFIX. Use check_wpe for external SDKs.")
endif()
set(inappwebview_prepare_owned_sdk ON)
include("../WpeSdk.cmake")
if(NOT inappwebview_owned_prefix OR NOT IS_DIRECTORY "${inappwebview_owned_prefix}")
  message(FATAL_ERROR "No local WPE SDK directory was selected for registration.")
endif()
inappwebview_managed_record(record "${inappwebview_owned_prefix}")
string(RANDOM LENGTH 20 ALPHABET "0123456789abcdef" suffix)
set(temporary "${inappwebview_owned_prefix}/ready.${suffix}")
file(WRITE "${temporary}" "${record}")
file(RENAME "${temporary}" "${inappwebview_owned_prefix}/ready")
message(STATUS "Recorded successful local WPE configuration/link check at ${inappwebview_owned_prefix}")
