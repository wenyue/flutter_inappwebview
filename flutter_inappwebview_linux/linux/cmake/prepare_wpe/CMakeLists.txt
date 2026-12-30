cmake_minimum_required(VERSION 3.10)
project(prepare_wpe LANGUAGES CXX)

# Explicit developer action. The fixed prefix and its actual SDK must already
# exist. This configures link probes only, and never builds/downloads an SDK.
set(inappwebview_prepare_owned_sdk ON)
include("../WpeSdk.cmake")
inappwebview_managed_record(record "${inappwebview_owned_prefix}")
string(RANDOM LENGTH 20 ALPHABET "0123456789abcdef" suffix)
set(temporary "${inappwebview_owned_prefix}/ready.${suffix}")
file(WRITE "${temporary}" "${record}")
file(RENAME "${temporary}" "${inappwebview_owned_prefix}/ready")
message(STATUS "Recorded successful local WPE configuration/link check at ${inappwebview_owned_prefix}")
