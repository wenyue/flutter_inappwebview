# WPE WebKit Backend for flutter_inappwebview_linux

This document describes how to install and configure WPE WebKit for the flutter_inappwebview Linux plugin.

## Probing an installed SDK

The first line of `linux/cmake/wpe-requirements` specifies the minimum
WebKit version. The following lines list pkg-config modules in search order.
Host setup tools can read this file before choosing distribution packages.

For a fixed-prefix installation, set `FLUTTER_INAPPWEBVIEW_WPE_PREFIX` to
the canonical installation directory before adding the plugin. An explicitly
empty value selects standard package discovery only. Leave the variable
undefined to retain the normal system-first, managed-SDK fallback.

```sh
cmake -S linux/cmake/check_wpe -B build/check-wpe \
  -DFLUTTER_INAPPWEBVIEW_WPE_PREFIX=/opt/wpe-webkit/2.54.5
```

The probe uses the same link checks as the plugin. On success,
`build/check-wpe/selection` contains the WebKit module name, version and
library directory on separate lines. The probe never writes to the SDK.
The installer owns helper executable checks and the fixed installation path.
With an explicit prefix the plugin and extension load libraries from that
installation. The Flutter bundle omits duplicate WPE libraries. Packagers
must supply the matching libraries, WebKit processes, injected bundle and
resources at their configured locations in addition to the Flutter bundle.

## Overview

This plugin uses WPE WebKit for offscreen web rendering. WPE WebKit is the official WebKit port for embedded systems:

1. **Designed for headless/offscreen rendering** - No GTK widget hierarchy required
2. **Excellent GPU integration** - Uses DMA-BUF for zero-copy texture sharing with Flutter
3. **Lower memory footprint** - No widget hierarchy overhead
4. **Perfect for embedded systems** - Raspberry Pi, set-top boxes, kiosks, etc.

The WPE backend exports frames directly as GPU textures via DMA-BUF or SHM buffers.

## Backend Selection

The plugin requires WPE WebKit 2.50 or newer for the WebKit APIs it uses.
It supports two backend APIs, with automatic selection at compile time:

| Backend | Package | Status | Description |
|---------|---------|--------|-------------|
| **WPEPlatform** | `wpe-platform-2.0` + `wpe-platform-headless-2.0` | **DEFAULT** | Modern API for WPE WebKit 2.40+. Recommended for new installations. |
| **WPEBackend-FDO** | `wpebackend-fdo-1.0` | Legacy Fallback | Used only when WPEPlatform is not available. For older systems. |

### Backend Detection Logic

The build system automatically selects the backend:

1. **If WPEPlatform is found and its WebKit API links** (`wpe-platform-2.0` and `wpe-platform-headless-2.0`):
   - WPEPlatform is used as the default backend
   - `HAVE_WPE_PLATFORM=1` is defined
   - WPEBackend-FDO is ignored even if available

2. **If WPEPlatform is unavailable or lacks the WebKit platform API** but WPEBackend-FDO is available:
   - WPEBackend-FDO is used as legacy fallback
   - `HAVE_WPE_BACKEND_LEGACY=1` is defined

3. **If neither is usable**: Build fails with an error message. After choosing
   a backend, all required WebKit and backend APIs must compile and link; a
   broken selected backend is not silently replaced by another one.

> **Note:** WPEPlatform and WPEBackend-FDO are **mutually exclusive** at compile time. You cannot use both simultaneously.

## Installation Options

You can either:
1. **Use pre-built packages** from your distribution (if available): https://wpewebkit.org/about/get-wpe.html
2. **Build from source** using official tarball releases (recommended for latest features): https://wpewebkit.org/release/

### Option 1: Use an installed compatible SDK

The default CMake configure uses normal pkg-config discovery, including CMake's
standard prefix search. A prepared SDK at a fixed installation prefix can be
selected with the usual `PKG_CONFIG_PATH` or `CMAKE_PREFIX_PATH`; no application
specific scripts or generated shell environment are required. The plugin
validates the linked WebKit API and uses the libraries from those same targets
for the runtime bundle.

If the selected SDK or backend changes, configure in a fresh build directory.
The plugin does not remove or modify the old build outputs. A WPE SDK may have
compiled-in helper paths; installing or copying its libraries elsewhere does
not guarantee that its WebKit process helpers will work.

CMake does not install or upgrade system packages, download or compile WPE,
or bypass SDK requirements. If the distribution lacks a compatible SDK, use
the explicit preparation instructions below or an independently verified SDK
from a compatible distribution. Only run system package installation after
the system owner has approved the effects. Do not disable security or
sandbox features to make the preparation succeed.

### Option 2: Build from Source

#### Prerequisites

Install the **required** build dependencies (optional features are listed separately below):

```bash
# Core build tools
sudo apt-get install -y \
  build-essential cmake ninja-build meson pkg-config \
  ruby ruby-dev python3 python3-pip \
  gperf unifdef

# GLib (required)
sudo apt-get install -y libglib2.0-dev

# Networking and security (required)
sudo apt-get install -y \
  libsoup-3.0-dev \
  libssl-dev libgnutls28-dev \
  libsecret-1-dev \
  libgcrypt20-dev libtasn1-dev

# Graphics and rendering (required)
sudo apt-get install -y \
  libepoxy-dev \
  libegl1-mesa-dev libgles2-mesa-dev \
  libxkbcommon-dev

# Image and font processing (required)
sudo apt-get install -y \
  libjpeg-dev libpng-dev libwebp-dev \
  libharfbuzz-dev libharfbuzz-icu0 libfreetype6-dev libfontconfig1-dev

# Text and internationalization (required)
sudo apt-get install -y \
  libicu-dev libxml2-dev \
  libhyphen-dev libenchant-2-dev

# Media and audio (required for ENABLE_VIDEO and ENABLE_WEB_AUDIO)
sudo apt-get install -y \
  libgstreamer1.0-dev \
  libgstreamer-plugins-base1.0-dev \
  libgstreamer-plugins-bad1.0-dev \
  gstreamer1.0-plugins-base gstreamer1.0-plugins-good

# Database and storage (required)
sudo apt-get install -y libsqlite3-dev

# WPE libraries (required)
sudo apt-get install -y libwpe-1.0-dev
```

> **Note:** Optional dependencies (libjxl, libavif, flite, libdrm, etc.) are listed in the "Installing All Optional Dependencies" section below. Install them for full feature support, or disable the corresponding CMake flags.

#### Optional Features and Dependencies

WPE WebKit has many optional features that are **enabled by default**. If you don't have the required dependencies installed, you must either install them or disable the feature via CMake flags.

##### Features Enabled by Default

| CMake Flag | Default | Min Version | Dependencies (Debian/Ubuntu) | Description |
|------------|---------|-------------|------------------------------|-------------|
| `USE_JPEGXL` | ON | 0.7.0 | `libjxl-dev` | JPEG XL image format support |
| `USE_AVIF` | ON | 0.9.0 | `libavif-dev` | AVIF image format support |
| `USE_WOFF2` | ON | 1.0.2 | `libwoff-dev` | WOFF2 web font support |
| `USE_LCMS` | ON | — | `liblcms2-dev` | Color management (Little CMS) |
| `USE_ATK` | ON | 2.16.0 | `libatk1.0-dev libatk-bridge2.0-dev` | Accessibility toolkit |
| `USE_GBM` | ON | — | `libgbm-dev` | Generic Buffer Management (GPU) |
| `USE_LIBDRM` | ON | — | `libdrm-dev` | Direct Rendering Manager |
| `USE_LIBBACKTRACE` | ON | — | `libbacktrace-dev` | Stack trace support |
| `USE_SKIA_OPENTYPE_SVG` | ON | — | — | Skia OpenType SVG font support |
| `ENABLE_SPEECH_SYNTHESIS` | ON | — | See speech options below | Text-to-speech support |
| `USE_FLITE` | ON | 2.2 | `flite1-dev` | Flite speech engine (used when speech enabled) |
| `USE_SPIEL` | OFF | — | `libspiel-dev` | Alternative speech engine (LibSpiel) |
| `ENABLE_XSLT` | ON | 1.1.13 | `libxslt1-dev` | XSLT transformation support |
| `ENABLE_INTROSPECTION` | ON | — | `gobject-introspection libgirepository1.0-dev` | GObject introspection |
| `ENABLE_DOCUMENTATION` | ON | — | `pip3 install gi-docgen` | API documentation generation |
| `ENABLE_JOURNALD_LOG` | ON | — | `libsystemd-dev` or `libelogind-dev` | Systemd journal logging |
| `ENABLE_BUBBLEWRAP_SANDBOX` | ON | — | `bubblewrap xdg-dbus-proxy libseccomp-dev` | Process sandboxing (Linux only) |
| `ENABLE_WEBDRIVER` | ON | — | — | WebDriver automation support |
| `ENABLE_PDFJS` | ON | — | — | PDF.js viewer |
| `ENABLE_VIDEO` | ON | — | GStreamer (see prerequisites) | HTML5 video support |
| `ENABLE_WEB_AUDIO` | ON | — | GStreamer (see prerequisites) | Web Audio API support |
| `ENABLE_GAMEPAD` | ON | 0.2.4 | `libmanette-0.2-dev` | Gamepad/controller support |
| `ENABLE_MEDIA_STREAM` | ON | — | GStreamer plugins | Camera/microphone access |
| `USE_GSTREAMER_WEBRTC` | OFF | — | `gstreamer1.0-plugins-bad` | GStreamer-based WebRTC |

##### Features Disabled by Default (Experimental/Advanced)

| CMake Flag | Default | Dependencies (Debian/Ubuntu) | Description |
|------------|---------|------------------------------|-------------|
| `ENABLE_WPE_PLATFORM` | OFF | See platform flags below | WPE 2.0 platform abstraction (**required for this plugin**, ⚠️ see note) |
| `ENABLE_WPE_PLATFORM_HEADLESS` | OFF | See platform flags below | Headless platform (**required for this plugin**, ⚠️ see note) |
| `ENABLE_ENCRYPTED_MEDIA` | OFF | Thunder/OCDM | Encrypted Media Extensions (EME/DRM) |
| `ENABLE_WPE_PLATFORM_DRM` | OFF | `libinput-dev libudev-dev libdrm-dev libgbm-dev` | DRM/KMS platform (requires `USE_GBM`) |
| `ENABLE_WPE_PLATFORM_WAYLAND` | OFF | `libwayland-dev wayland-protocols` | Wayland platform |
| `ENABLE_WPE_QT_API` | OFF | Qt5/Qt6 development packages | Qt/QML API bindings |
| `USE_QT6` | OFF | `qt6-base-dev qt6-declarative-dev` | Use Qt6 instead of Qt5 (requires `ENABLE_WPE_PLATFORM`) |
| `ENABLE_WPE_1_1_API` | OFF | — | Build WPE 1.1 API instead of 2.0 |

> **⚠️ WPEPlatform for this Plugin:** The `ENABLE_WPE_PLATFORM` flags above are for **building WPE WebKit from source**. To use the modern WPEPlatform backend with this Flutter plugin (the default), you must enable `ENABLE_WPE_PLATFORM=ON` and `ENABLE_WPE_PLATFORM_HEADLESS=ON` when building WPE WebKit. If these are disabled, the plugin will fall back to WPEBackend-FDO.

##### Disabling Optional Features

To disable a feature, pass `-D<FLAG>=OFF` to cmake. Example:

```bash
cmake -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=$WPE_PREFIX \
  -DPORT=WPE \
  -DUSE_JPEGXL=OFF \
  -DUSE_AVIF=OFF \
  -DENABLE_SPEECH_SYNTHESIS=OFF \
  -DENABLE_DOCUMENTATION=OFF \
  -DENABLE_INTROSPECTION=OFF  \
  -DENABLE_WPE_PLATFORM=ON \
  -DENABLE_WPE_PLATFORM_HEADLESS=ON \
  # ... other options
```

##### Build scope

Keep the protections and features required by the embedding application,
including the WebKit sandbox and WebCrypto. Disabling developer documentation
or introspection is different from removing runtime protections. Do not
disable sandboxing to compensate for missing native dependencies.

##### Feature-Complete Build (WPE 2.0 with All Features)

For a full-featured WPE 2.0 build with all optional features enabled:

```bash
cmake -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=$WPE_PREFIX \
  -DPORT=WPE \
  -DENABLE_DOCUMENTATION=OFF \
  -DENABLE_INTROSPECTION=ON \
  -DENABLE_BUBBLEWRAP_SANDBOX=ON \
  -DENABLE_WEBDRIVER=ON \
  -DENABLE_MINIBROWSER=OFF \
  -DENABLE_PDFJS=ON \
  -DENABLE_VIDEO=ON \
  -DENABLE_WEB_AUDIO=ON \
  -DENABLE_SPEECH_SYNTHESIS=ON \
  -DENABLE_XSLT=ON \
  -DENABLE_GAMEPAD=ON \
  -DENABLE_JOURNALD_LOG=ON \
  -DUSE_AVIF=ON \
  -DUSE_WOFF2=ON \
  -DUSE_JPEGXL=ON \
  -DUSE_LCMS=ON \
  -DUSE_ATK=ON \
  -DUSE_GBM=ON \
  -DUSE_LIBDRM=ON \
  -DUSE_LIBBACKTRACE=ON \
  -DUSE_FLITE=ON \
  -DUSE_GSTREAMER_WEBRTC=ON \
  -DENABLE_WPE_PLATFORM=ON \
  -DENABLE_WPE_PLATFORM_HEADLESS=ON
```

> **Note:** This requires all optional dependencies to be installed (see "Installing All Optional Dependencies" above).

##### Installing All Optional Dependencies

To install **all** optional dependencies for a full-featured build:

```bash
# Image format support
sudo apt-get install -y \
  libjxl-dev \
  libavif-dev \
  libwoff-dev \
  libopenjp2-7-dev

# Color management
sudo apt-get install -y liblcms2-dev

# Accessibility
sudo apt-get install -y libatk1.0-dev libatk-bridge2.0-dev

# Graphics/GPU (required for USE_GBM and USE_LIBDRM)
sudo apt-get install -y libdrm-dev libgbm-dev

# Debugging
sudo apt-get install -y libbacktrace-dev

# Speech synthesis (choose one)
sudo apt-get install -y flite1-dev  # Flite (default)
# OR: sudo apt-get install -y libspiel-dev  # LibSpiel (alternative)

# XSLT
sudo apt-get install -y libxslt1-dev

# GObject introspection & documentation
sudo apt-get install -y gobject-introspection libgirepository1.0-dev
pip3 install gi-docgen

# Systemd logging
sudo apt-get install -y libsystemd-dev

# Sandboxing
sudo apt-get install -y bubblewrap xdg-dbus-proxy libseccomp-dev

# Gamepad support
sudo apt-get install -y libmanette-0.2-dev libevdev-dev

# WebRTC with GStreamer
sudo apt-get install -y gstreamer1.0-plugins-bad

# WPE Platform DRM (for ENABLE_WPE_PLATFORM_DRM)
sudo apt-get install -y libinput-dev libudev-dev

# WPE Platform Wayland (for ENABLE_WPE_PLATFORM_WAYLAND)
sudo apt-get install -y libwayland-dev wayland-protocols

# Qt6 support (for ENABLE_WPE_QT_API with USE_QT6)
# sudo apt-get install -y qt6-base-dev qt6-declarative-dev
```

##### Common Build Errors and Fixes

| Error Message | Solution |
|---------------|----------|
| `libjxl is required for USE_JPEGXL` | Install `libjxl-dev` OR add `-DUSE_JPEGXL=OFF` |
| `libavif 0.9.0 is required for USE_AVIF` | Install `libavif-dev` OR add `-DUSE_AVIF=OFF` |
| `libwoff2dec is required for USE_WOFF2` | Install `libwoff-dev` OR add `-DUSE_WOFF2=OFF` |
| `libcms2 is required for USE_LCMS` | Install `liblcms2-dev` OR add `-DUSE_LCMS=OFF` |
| `atk is required for USE_ATK` | Install `libatk1.0-dev libatk-bridge2.0-dev` OR add `-DUSE_ATK=OFF` |
| `libbacktrace is required for USE_LIBBACKTRACE` | Install `libbacktrace-dev` OR add `-DUSE_LIBBACKTRACE=OFF` |
| `Flite is needed for ENABLE_SPEECH_SYNTHESIS` | Install `flite1-dev` OR add `-DENABLE_SPEECH_SYNTHESIS=OFF` |
| `LibSpiel is needed for ENABLE_SPEECH_SYNTHESIS` | Install `libspiel-dev` OR use Flite instead |
| `libxslt is required for ENABLE_XSLT` | Install `libxslt1-dev` OR add `-DENABLE_XSLT=OFF` |
| `GObjectIntrospection is needed for ENABLE_INTROSPECTION` | Install `gobject-introspection libgirepository1.0-dev` OR add `-DENABLE_INTROSPECTION=OFF` |
| `gi-docgen is needed for ENABLE_DOCUMENTATION` | Run `pip3 install gi-docgen` OR add `-DENABLE_DOCUMENTATION=OFF` |
| `libsystemd or libelogind are needed for ENABLE_JOURNALD_LOG` | Install `libsystemd-dev` OR add `-DENABLE_JOURNALD_LOG=OFF` |
| `GBM is required for USE_GBM` | Install `libgbm-dev` OR add `-DUSE_GBM=OFF` (disables GPU process) |
| `libdrm is required for USE_LIBDRM` | Install `libdrm-dev` OR add `-DUSE_LIBDRM=OFF` |

#### Explicit, fixed-prefix SDK preparation

Prefer the supported distribution's development packages if they satisfy the
plugin's minimum version and link checks. For example, the official Ubuntu
[22.04 WPE package](https://packages.ubuntu.com/jammy/libwpewebkit-1.0-dev)
is 2.36, which is too old for this plugin. At present this project has not
verified a compatible prebuilt WPE SDK for Ubuntu 22.04 and 24.04. The following
is a fixed-source preparation starting point, not a binary compatibility
certification for those systems. A host owner must prepare the supported build
dependencies separately.

Choose a new, user-owned absolute prefix for the host's distribution,
architecture and compiler. For the plugin's optional automatic local discovery,
native Ubuntu 22.04/24.04 x86_64 uses the following fixed location (the actual
directory is not created by the plugin):

```bash
# Set only during explicit SDK preparation; a later Flutter shell need not source it.
case "${XDG_DATA_HOME:-}" in /*) DATA_HOME="$XDG_DATA_HOME";; *) DATA_HOME="$HOME/.local/share";; esac
# Select the actual host version (22.04 or 24.04) and do not relocate this directory.
WPE_PREFIX="$DATA_HOME/flutter_inappwebview/wpe/ubuntu-24.04/x86_64/2.54.5"
```

Use the corresponding 22.04 path on Ubuntu 22.04. This optional mechanism does
not claim compatibility across distributions, architectures or cross-toolchains.
Keep the prefix fixed: WebKit embeds the installed helper-process path.
Reuse only the same verified SDK and host ABI, never a moved or partly compiled directory. Limit the initial compile to two jobs;
do not run it automatically from an application configure.

These example release versions are pinned for reproducibility, not an automatic
upgrade policy. Check the upstream stable updates and
[release verification instructions](https://wpewebkit.org/release/verify/)
before a new preparation. Verify the published SHA-256 digest and release
signature before extracting any archive.

- [libwpe 1.16.3](https://wpewebkit.org/release/libwpe-1.16.3.html):
  `c880fa8d607b2aa6eadde7d6d6302b1396ebc38368fe2332fa20e193c7ee1420`.
- [WPE WebKit 2.54.5](https://wpewebkit.org/release/wpewebkit-2.54.5.html):
  `f9b8bad19d2873a5a433b2d69877319ad1d910cb10fce7d35e2ae8ac42f6f77c`.
- Only for legacy FDO,
  [WPEBackend-fdo 1.16.1](https://wpewebkit.org/release/wpebackend-fdo-1.16.1.html):
  `544ae14012f8e7e426b8cb522eb0aaaac831ad7c35601d1cf31d37670e0ebb3b`.

After fetching and verifying the official sources, use the following separate
build steps inside their extracted source directories. Do not use sudo for
these builds or their installs. A failed preparation is not a reusable SDK;
keep its build log and use the existing versioned SDK only if it still passes
the native checks.

```bash
# Select an unused user-owned prefix specific to this host and toolchain.
# Set WPE_PREFIX to that absolute path before preparing either dependency.
case "$WPE_PREFIX" in /*) ;; *) exit 1 ;; esac
test ! -e "$WPE_PREFIX" && test ! -L "$WPE_PREFIX" || exit 1

# From the verified libwpe-1.16.3 source directory:
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$WPE_PREFIX" -DCMAKE_INSTALL_LIBDIR=lib || exit 1
cmake --build build --parallel 2 && cmake --install build || exit 1

# From the verified wpewebkit-2.54.5 source directory:
export PKG_CONFIG_PATH="$WPE_PREFIX/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$WPE_PREFIX" -DCMAKE_INSTALL_LIBDIR=lib \
  -DCMAKE_INSTALL_RPATH="$WPE_PREFIX/lib" -DPORT=WPE \
  -DENABLE_DOCUMENTATION=OFF -DENABLE_DEVELOPER_MODE=OFF \
  -DENABLE_BUBBLEWRAP_SANDBOX=ON -DENABLE_WPE_PLATFORM=ON \
  -DENABLE_WPE_PLATFORM_HEADLESS=ON -DENABLE_WPE_LEGACY_API=ON \
  -DUSE_JPEGXL=ON || exit 1
cmake --build build --parallel 2 && cmake --install build || exit 1
```

If using the older FDO backend instead, prepare its verified source separately
against the same fixed prefix and follow the upstream release compatibility
table and Meson build instructions. Do not symlink an unrelated system library
into this SDK. Once prepared, configure the plugin or its consumer with ordinary
pkg-config or CMake prefix discovery, or use the optional local registration
below. No system-wide library cache change is needed. Actual cold and warm
builds and a normal WebView runtime check are still required before publishing or recommending a prebuilt SDK for a
particular host.

#### Register a prepared local SDK (optional)

A compatible standard pkg-config/CMake SDK remains the first choice. Only if
that SDK is absent or explicitly older than 2.50 does the plugin consider the
fixed local location above. A broken compatible SDK is an error, not a reason
to switch automatically. If explicit CMake search prefixes are enabled and the
standard metadata cannot be resolved, configuration also stops: a narrower
pkg-config enumeration cannot prove absence in that broader search context.
Correct the explicit SDK search configuration before retrying. The local prefix must already contain the SDK
prepared from verified sources or another trusted compatible supply; this
project does not currently publish such a binary SDK.

From the Linux plugin package directory, run the following explicit, separate
configuration with an unused developer-owned build directory:

```bash
cmake -S linux/cmake/prepare_wpe -B /path/to/unused-wpe-check-build
```

It performs the plugin's ordinary compile/link checks against the fixed WPE
2.54.5 prefix, using existing tools and host dependencies. It does not fetch
sources, build WebKit, install packages, edit shell startup or create the SDK
directory. Only successful checks write a small plain-data `ready` record
atomically inside the fixed prefix. It records local configuration/link
success, not source authentication, integrity of all files, runtime helpers
or cold-machine compatibility. On every later plugin configuration the
normal package, version, link and exact library checks still run; mismatched,
relocated or unregistered SDKs are not automatically repaired. A new shell
can then discover the registered SDK without exports or a change to the
embedding application. To use a different supported SDK explicitly, use
ordinary pkg-config/CMake discovery in a fresh build directory.

#### Verify Installation

```bash
# Check pkg-config can find the libraries
pkg-config --modversion wpe-webkit-2.0
# (OPTIONAL - only for legacy fallback)
pkg-config --modversion wpebackend-fdo-1.0
pkg-config --modversion wpe-1.0
```

If pkg-config doesn't find the libraries, add the installation path:

```bash
export PKG_CONFIG_PATH=$WPE_PREFIX/lib/pkgconfig:$WPE_PREFIX/lib/$(uname -m)-linux-gnu/pkgconfig:$PKG_CONFIG_PATH
```

## Building the Flutter Plugin

The plugin automatically detects WPE libraries via pkg-config. When WPE is found, it:

1. **Compiles with the WPE backend**
2. **By default, bundles WPE libraries** into the Flutter app's `lib/` directory
3. **Includes matching SDK library aliases** without choosing a different library version

### Build Your App

```bash
cd your_flutter_app
flutter build linux --release
```

During configure, the plugin checks the selected SDK version and the actual
modern or legacy link API. A missing or inconsistent SDK fails before the
plugin is compiled; the runtime bundle uses its selected targets.

### Run Your App

Run the app with the selected WPE runtime installed:

```bash
# x64 architecture
./build/linux/x64/release/bundle/your_app

# ARM64 architecture
./build/linux/arm64/release/bundle/your_app
```

### What Gets Bundled

Without an explicit prefix, the plugin exports libraries from the WebKit and
libwpe targets and its selected backend, including any existing aliases that
resolve to those exact files. It never searches a general system directory
for substitute library versions after linking. The Flutter application copies
that list into its normal bundle. This does not relocate WebKit's installed
helper processes or replace other host runtime dependencies. An actual
WebView runtime check on the target system remains necessary.

## Architecture

```
Flutter App
    │
    ▼
flutter_inappwebview Dart layer
    │
    ▼
Method Channel
    │
    ▼
InAppWebView (C++)
    │
    ├──► WebKitWebView (WPE WebKit)
    │         │
    │         ▼
    │    ┌─────────────────────────────────────┐
    │    │  WPE Backend (compile-time choice)  │
    │    ├─────────────────────────────────────┤
    │    │  WPEPlatform (DEFAULT)              │
    │    │    - wpe-platform-2.0               │
    │    │    - wpe-platform-headless-2.0      │
    │    │    - Modern API (WPE WebKit 2.40+)  │
    │    ├─────────────────────────────────────┤
    │    │  WPEBackend-FDO (LEGACY FALLBACK)   │
    │    │    - wpebackend-fdo-1.0             │
    │    │    - For older systems              │
    │    └─────────────────────────────────────┘
    │         │
    │         ▼
    └──► Flutter Texture ◄──── SHM Buffer / DMA-BUF
```

## Troubleshooting

### "WPE WebKit not found"

Ensure pkg-config can find the libraries:

```bash
# Core WPE WebKit library (required)
pkg-config --cflags --libs wpe-webkit-2.0
pkg-config --cflags --libs wpe-1.0

# WPEPlatform (default backend) - check if available
pkg-config --cflags --libs wpe-platform-2.0
pkg-config --cflags --libs wpe-platform-headless-2.0

# WPEBackend-FDO (legacy fallback) - check if available
pkg-config --cflags --libs wpebackend-fdo-1.0
```

If not found, add the installation prefix:

```bash
export PKG_CONFIG_PATH=/usr/local/lib/pkgconfig:/usr/local/lib/$(uname -m)-linux-gnu/pkgconfig:$PKG_CONFIG_PATH
```

### "Failed to load WPEBackend-default.so"

This error only applies to the **WPEBackend-FDO (legacy)** backend. If you're using WPEPlatform, you won't see this error.

Verify that the selected FDO SDK provides its own backend library at the
expected location. For an explicitly prepared user-owned prefix, refer to the
matching SDK installation instructions and keep any required alias inside that
prefix or the application bundle. Do not change system library aliases or
point the plugin at an unrelated SDK to work around a loader error.

### Build errors for WPE WebKit

If you encounter missing dependency errors during `cmake`:

```bash
# If you see "gi-docgen not found"
pip3 install gi-docgen

# If you see "unifdef not found"
sudo apt-get install unifdef

# If you see "gperf not found"
sudo apt-get install gperf

# If you see "ruby not found"
sudo apt-get install ruby ruby-dev

# If you see GObject introspection errors
sudo apt-get install gobject-introspection libgirepository1.0-dev
```

### Libraries not bundled

If libraries aren't being bundled, check:

1. CMake output for "Will bundle" messages
2. Library paths are correct in pkg-config

## Resources

- [WPE WebKit Official Site](https://wpewebkit.org/)
- [WPE WebKit API Reference](https://webkitgtk.org/reference/wpe-webkit-2.0/stable/)
- [Release Downloads](https://wpewebkit.org/release/)
- [Release Schedule](https://wpewebkit.org/release/schedule/)
