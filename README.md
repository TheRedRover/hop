# HOP -- Hands-Off Provisioning

*Before the first hop.*

HOP connects a headless Linux device to Wi-Fi using a nearby laptop and
Bluetooth Low Energy (BLE). The operator enters the network settings on the
laptop. The device needs no keyboard, display or shell access, and neither side
needs internet access or a shared network to begin setup.

## Build

Use CMake 3.20 or newer, a C++20 compiler, pkg-config, libsystemd,
OpenSSL 3 and GoogleTest.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Set `HOP_LOG_LEVEL` to `debug`, `info`, `notice`, `warning` or `err` to choose how much the
programs log. The default is `info`.
