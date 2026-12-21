# HOP -- Hands-Off Provisioning

*Before the first hop.*

HOP aims to connect a headless Linux device to Wi-Fi using a nearby laptop
and Bluetooth Low Energy (BLE). The operator enters the network settings on
the laptop. The device needs no keyboard, display or shell access. Neither
endpoint needs internet access or a shared network to begin setup.

**Status** -- The build generates a shared CBOR encoder and decoder. End-to-end provisioning is still in development.

## Planned components

| Directory | Component | Responsibility |
| --- | --- | --- |
| `lib/` | `libhop` | Shared protocol, validation and authenticated session handling |
| `daemon/` | `hopd` | C++ service using BlueZ for BLE and NetworkManager for Wi-Fi |
| `configurator/` | `hop-configurator` | Laptop application for device selection, setup and recovery |

## Build and test the protocol

Use CMake 3.20+, a C11/C++20 toolchain, pkg-config, libsystemd 252+, libuuid, GoogleTest,
GoogleMock and Python 3.11+ with venv. From a fresh checkout, prepare the host tools once.

```sh
python3 -m venv .local/cddl
. .local/cddl/bin/activate
python -m pip install cddl-verifier cbor2==5.6.5 zcbor==0.9.3
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Maintain the wire schema in `docs/protocol/messages.cddl` and the C++ types in
`lib/include/hop/provisioning/` independently. Test each message against a CBOR
example to detect disagreements in field layout, version or message code.

CMake passes the schema to the host `zcbor` executable on `PATH`. Its `--copy-sources` option puts the
matching C runtime alongside the codec in `build/lib/generated/`. Python runs on
the build host only. To select a specific tool, use `-DZCBOR_EXECUTABLE=/path/to/zcbor`.

Keep the schema within the zcbor 0.9.3 subset. Use inline headers and named
map alternatives. zcbor checks `.size` only where a type is defined, so give
each length limit its own type, as `ssid` and the passphrases do. The decoder
then checks SSID and passphrase lengths, and the daemon checks printable ASCII
before accepting an attempt. The encoder validates the settings before sending.

## Planned completion and retry behaviour

- If the Wi-Fi connection fails, the technician can correct the credentials and start a new attempt.
- After a successful connection, `hopd` closes configuration writes. BLE stays available for
  authenticated result retrieval until acknowledgement. Attempts live only in memory, so a
  restart of `hopd` or the device loses the attempt in progress and the technician retries.
- If the laptop times out, it shows **Result unknown**. **Try again** reconnects and sends
  `GetResult` with the original attempt ID. This retrieves the outcome without connecting again.
- The laptop saves the successful `Result` and sends `Acknowledge`. After a matching
  acknowledgement, `hopd` creates its completion flag, stops BLE setup and exits successfully.
- On later boots, `hopd` exits without starting BLE if the flag exists. Deleting the flag
  reopens setup. Changing networks after setup is outside the demo scope.

See [the device state model](docs/design.md#d5-device-state-model) for the
transitions and restart behaviour.

## CBOR map ordering

HOP v1 requires strictly increasing numeric keys in every map, including nested
maps. The zcbor 0.9.3 decoder expects fields in schema order. Keep CDDL entries
sorted and test the encoded bytes since CDDL alone does not enforce key order.

## TODO

- [ ] Revisit `--unordered-maps` when a stable zcbor release supports it.
  Test reordered input and all seven message types before upgrading. Keep v1
  encoders writing sorted keys so existing devices can still decode messages.
