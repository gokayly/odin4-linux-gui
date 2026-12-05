# Odin4 GUI (Linux)

Unofficial open-source Linux GTK3 desktop interface and standalone AppImage powered by [Llucs/odin4](https://github.com/Llucs/odin4) (`v7.3.1`, Apache-2.0).

![Odin4 GUI](assets/screenshot.png)

> **Disclaimer:** This project is an independent, unofficial open-source tool and is not affiliated with, endorsed by, or sponsored by Samsung Electronics.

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

Install the udev rule so non-root users can access Samsung Download Mode devices and prevent `ModemManager` interference:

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

Powered by [Llucs/odin4](https://github.com/Llucs/odin4) under the Apache License 2.0.
