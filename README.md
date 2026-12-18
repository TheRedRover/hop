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

## Protocol schema tests

With Python 3, venv and the C++ test dependencies installed, run the following
from the repository root to check CBOR examples against `docs/protocol/messages.cddl`.

```sh
python3 -m venv .local/cddl
.local/cddl/bin/python -m pip install cddl-verifier
cmake -S . -B build -DBUILD_TESTING=ON -DPython3_EXECUTABLE="$PWD/.local/cddl/bin/python"
ctest --test-dir build -L protocol --output-on-failure
```
