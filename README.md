<div align="center">

<img src="assets/odin4-logo.png" alt="Odin4 GUI Logo" width="140" />

# Odin4 GUI

Native Linux GTK3 firmware flashing interface & standalone AppImage powered by [Llucs/odin4](https://github.com/Llucs/odin4)

[![License](https://img.shields.io/github/license/gokayly/odin4-linux-gui?color=2563EB)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Linux%20x86__64%20%7C%20i686-2563EB)](#download)
[![Package](https://img.shields.io/badge/package-AppImage-16A34A)](#download)
[![UI](https://img.shields.io/badge/UI-GTK3-2563EB)](#features)
[![Language](https://img.shields.io/badge/language-C%20%2F%20C%2B%2B-00599C)](#building-from-source)
[![Release](https://img.shields.io/github/v/release/gokayly/odin4-linux-gui?color=2563EB)](https://github.com/gokayly/odin4-linux-gui/releases/latest)
[![Release Date](https://img.shields.io/github/release-date/gokayly/odin4-linux-gui?color=16A34A)](https://github.com/gokayly/odin4-linux-gui/releases/latest)

[![GitHub Stars](https://img.shields.io/github/stars/gokayly/odin4-linux-gui?style=social)](https://github.com/gokayly/odin4-linux-gui/stargazers)
[![Downloads](https://img.shields.io/github/downloads/gokayly/odin4-linux-gui/total?color=16A34A)](https://github.com/gokayly/odin4-linux-gui/releases)
[![Repo Size](https://img.shields.io/github/repo-size/gokayly/odin4-linux-gui?color=2563EB)](https://github.com/gokayly/odin4-linux-gui)

<br />

<img src="assets/screenshot.png" alt="Odin4 GUI Screenshot" width="760" />

</div>

> **Disclaimer:** This project is an independent, unofficial open-source tool and is not affiliated with, endorsed by, or sponsored by Samsung Electronics.

## Download

Grab the latest standalone AppImage from the [Releases](https://github.com/gokayly/odin4-linux-gui/releases/latest) page:

- **64-bit Linux (`x86_64`):** `Odin4-7.3.1-x86_64.AppImage`
- **32-bit Linux (`i686`):** `Odin4-7.3.1-i686.AppImage`

Requires Linux with **GLIBC 2.38+** (Ubuntu 24.04+, Linux Mint 22+, Debian 13+, Fedora 39+, Arch, Manjaro, openSUSE).

## Features

- Native GTK3 desktop UI with 8-slot status, progress, and `ID:COM` view
- `Log`, `Options`, and `Pit` tabs with live PIT reading and `.pit` file inspection
- `BL`, `AP`, `CP`, `CSC` (`HOME_CSC`), and `USERDATA` slots with drag-and-drop and native desktop file picker (`xdg-desktop-portal`)
- Direct C++23 integration with `Llucs/odin4` (`libusb-1.0`, Crypto++ MD5 verification, LZ4 streaming)
- Standalone AppImages for **64-bit (`x86_64`)** and **32-bit (`i686`)** Linux, plus bundled CLI mode (`--cli`)

## Usage

```bash
chmod +x Odin4-7.3.1-x86_64.AppImage
./Odin4-7.3.1-x86_64.AppImage
```

32-bit Linux (`i686`):

```bash
chmod +x Odin4-7.3.1-i686.AppImage
./Odin4-7.3.1-i686.AppImage
```

CLI mode:

```bash
./Odin4-7.3.1-x86_64.AppImage --cli -l
```

## Linux USB Permissions (`udev`)

Click **Options → USB Rules** inside the app, or install manually:

```bash
sudo cp vendor/odin4/udev/60-odin4.rules /etc/udev/rules.d/60-odin4.rules
sudo udevadm control --reload-rules && sudo udevadm trigger
```

## Building from Source

Dependencies: `cmake`, `ninja`, `g++` (C++23), `libgtk-3-dev` / `gtk3-devel`, `libusb-1.0-0-dev` / `libusb1-devel`, `libcrypto++-dev` (static `libcryptopp.a`), `squashfs-tools`.

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel
./build/release/odin4_tests
./packaging/build_appimage.sh x86_64
```

## License

Powered by [Llucs/odin4](https://github.com/Llucs/odin4) under the [Apache License 2.0](LICENSE).
