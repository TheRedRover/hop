# HOP -- Hands-Off Provisioning

*Before the first hop.*

HOP aims to connect a headless Linux device to Wi-Fi using a nearby laptop
and Bluetooth Low Energy (BLE). The operator enters the network settings on
the laptop. The device needs no keyboard, display or shell access. Neither
endpoint needs internet access or a shared network to begin setup.

**Status** -- Design only. There is no runnable demo yet.

## Planned components

| Directory | Component | Responsibility |
| --- | --- | --- |
| `lib/` | `libhop` | Shared protocol, validation and authenticated session handling |
| `daemon/` | `hopd` | C++ service using BlueZ for BLE and NetworkManager for Wi-Fi |
| `configurator/` | `hop-configurator` | Laptop application for device selection, setup and recovery |
