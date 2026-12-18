# HOP -- Hands-Off Provisioning

*Before the first hop.*

HOP aims to connect a headless Linux device to Wi-Fi using a nearby laptop
and Bluetooth Low Energy (BLE). The operator enters the network settings on
the laptop. The device needs no keyboard, display or shell access. Neither
endpoint needs internet access or a shared network to begin setup.

**Status** -- The library encodes Accepted messages. End-to-end provisioning is still in development.

## Planned components

| Directory | Component | Responsibility |
| --- | --- | --- |
| `lib/` | `libhop` | Shared protocol, validation and authenticated session handling |
| `daemon/` | `hopd` | C++ service using BlueZ for BLE and NetworkManager for Wi-Fi |
| `configurator/` | `hop-configurator` | Laptop application for device selection, setup and recovery |

## Build and test the protocol

Use CMake 3.20+, a C11/C++20 toolchain, pkg-config, libsystemd, GoogleTest,
GoogleMock and Python 3.11+ with venv. From a fresh checkout, prepare the host tools once.

```sh
python3 -m venv .local/cddl
. .local/cddl/bin/activate
python -m pip install cddl-verifier cbor2==5.6.5 zcbor==0.9.3
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Define message codes once in `docs/protocol/messages.cddl` as `TYPE-NAME = number`
using unique decimal values from 1 to 255. The build generates `MessageType`,
`parse_message_type()` and `to_string()` in `build/lib/generated/include/hop/provisioning/message_type.hpp`.

CMake passes the same schema directly to `scripts/generate_protocol.py` and
the host `zcbor` executable on `PATH`. Its `--copy-sources` option puts the
matching C runtime alongside the codec in `build/lib/generated/`. Python runs on
the build host only. To select a specific tool, use `-DZCBOR_EXECUTABLE=/path/to/zcbor`.

Keep the schema within the zcbor 0.9.3 subset. Use inline headers and named
map alternatives. CDDL checks WPA2-compatible passphrase length. Always call
`hop::wifi::is_valid_credentials()` after decoding to enforce printable ASCII
and reject empty WPA3 passphrases.

## CBOR map ordering

HOP v1 requires strictly increasing numeric keys in every map, including nested
maps. The zcbor 0.9.3 decoder expects fields in schema order. Keep CDDL entries
sorted and test the encoded bytes since CDDL alone does not enforce key order.

## TODO

- [ ] Revisit `--unordered-maps` when a stable zcbor release supports it.
  Test reordered input and all seven message types before upgrading. Keep v1
  encoders writing sorted keys so existing devices can still decode messages.
