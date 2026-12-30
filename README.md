# HOP -- Hands-Off Provisioning

*Before the first hop.*

HOP connects a headless Linux device to Wi-Fi using a nearby laptop and
Bluetooth Low Energy (BLE). The operator enters the network settings on the
laptop. The device needs no keyboard, display or shell access, and neither side
needs internet access or a shared network to begin setup.

## How it works

| Directory | Component | Role |
| --- | --- | --- |
| `daemon/` | `hopd` | Service on the device. It advertises over BLE, serves one configurator at a time and joins Wi-Fi through NetworkManager. |
| `configurator/` | `hop-configurator` | Qt 6 application for a Linux laptop. It finds devices, sends the network and shows how each attempt ends. |
| `lib/` | `libhop` | Code both sides share: messages, validation, TLS sessions and logging. The configurator core in `lib/include/hop/configurator/` uses no Linux API, so a client for another platform needs only its own scanner and transport. |
| `tests/end_to_end/` | | Runs hopd's parts and the configurator core against each other in one process. |

Each device ships with a device ID of eight upper-case hex digits and its own 256-bit
pre-shared key (PSK). The device keeps both in `/etc/hop`, and the operator gets them in an
inventory file. Nothing else is shared in advance.

```mermaid
flowchart LR
    inventory[("Inventory CSV<br>device_id,psk")] --> gui
    subgraph laptop [Laptop]
        gui[hop-configurator]
    end
    subgraph device [Device]
        hopd --- config[("/etc/hop<br>device-id, psk")]
        hopd --- flag[("/var/lib/hop<br>configured")]
        hopd -- D-Bus --> nm[NetworkManager]
    end
    gui -- "BLE L2CAP channel<br>TLS 1.3 with the PSK" --> hopd
    nm -- Wi-Fi --> ap((Access point))
```

A successful setup runs as follows:

```mermaid
sequenceDiagram
    participant C as hop-configurator
    participant D as hopd
    participant N as NetworkManager
    D-->>C: Advertises HOP-3F9A12C4
    C->>D: Connects to L2CAP PSM 0x0080
    C->>D: TLS 1.3 handshake with the device ID and PSK
    C->>D: GetStatus
    D->>C: Idle
    C->>D: Configure(attempt ID, SSID, passphrase)
    D->>C: Accepted
    D->>N: Adds an in-memory profile and activates it
    N-->>D: Connected
    D->>N: Saves the profile
    D->>C: Result(success)
    C->>D: Acknowledge(attempt ID)
    D->>D: Writes /var/lib/hop/configured and exits
    C->>C: Waits for the hang-up, then drops the BLE link
```

## Security

- Every message travels inside TLS 1.3, which OpenSSL runs with an external PSK. The device ID is
  the PSK identity. A configurator without the device's key fails the handshake, and so does a
  device that pretends to be another.
- The session allows only `TLS_AES_128_GCM_SHA256` and always mixes in an ephemeral (EC)DHE key,
  so a key that leaks later does not decrypt earlier sessions. There are no certificates, no
  session tickets and no 0-RTT.
- The BLE link is not paired. TLS already authenticates both ends, and pairing would need a
  display or a button on the device.
- Neither program logs Wi-Fi passphrases or keys. Buffers that held them are wiped, and the
  D-Bus call that carries the passphrase to NetworkManager is marked sensitive.
- NetworkManager keeps the new profile in memory until the device has joined, and saves it only
  then. If hopd stops during an attempt, its next start deletes the unsaved profiles it created,
  so a stale profile cannot keep the device off its previous network.

## The device: hopd

hopd runs under systemd as `hopd.service`. It reads `device-id` and `psk` from `/etc/hop`,
advertises the BLE local name `HOP-<device ID>` and accepts connections on L2CAP PSM `0x0080`.
While one configurator is connected, it turns any other away.

### Provisioning states

A state machine without I/O decides every reply. It lives in memory and holds attempt IDs and
result codes, never credentials. It has four states:

| State | Meaning | Holds |
| --- | --- | --- |
| Idle | No attempt since hopd started. | Nothing |
| Starting | NetworkManager is joining the network for the accepted attempt. | Attempt ID |
| Failed | The latest attempt failed. A new attempt may start, but not under this ID. | Attempt ID and result code |
| Configured | The device joined the network and saved the profile. It waits for the Acknowledge. | Attempt ID |

Rounded boxes are states, flags are requests from the configurator, and hexagons are Wi-Fi
outcomes from NetworkManager:

```mermaid
flowchart TD
    boot((Start)) --> idle([Idle])
    idle --> configure>Configure]
    failed([Failed]) --> retry>Configure, new ID]
    configure --> starting([Starting])
    retry --> starting
    starting --> wifi_failed{{Wi-Fi failed}}
    starting --> wifi_connected{{Wi-Fi connected}}
    starting --> unknown{{Outcome unknown}}
    wifi_failed --> failed
    wifi_connected --> configured([Configured])
    unknown --> crash(((Exit, failure)))
    configured --> ack>Acknowledge]
    ack --> done(((Exit, success)))
```

What each state does with each request:

**Idle**

- GetStatus: replies Idle.
- Configure: replies Accepted, starts Wi-Fi and enters Starting. An invalid SSID or passphrase
  gets Error `InvalidCredentials` instead.
- Acknowledge: ignored.

**Starting**

- GetStatus: replies Progress.
- Configure: replies Error `AttemptActive`.
- Acknowledge: ignored.
- Wi-Fi connected: sends Result with success and enters Configured.
- Wi-Fi failed: sends Result with the failure code and enters Failed.

**Failed**

- GetStatus: replies Result with the failure code.
- Configure: as in Idle, except that the failed attempt ID gets Error `AttemptAlreadyCompleted`.
  Invalid credentials are reported first, so the configurator learns what to fix.
- Acknowledge: ignored.

**Configured**

- GetStatus: replies Result with success.
- Configure: replies Error `ConfigurationClosed`.
- Acknowledge with the successful attempt ID: closes setup without a reply. Any other ID is
  ignored.

Further rules:

- An Error never changes the state.
- Wi-Fi outcomes arrive only in Starting, because no other attempt can start before the running
  one ends.
- The final Result goes to the latest connection that received Accepted or Progress. If that
  connection has closed, the state changes anyway, and the next GetStatus reports the Result.
- A failure is one of `Interrupted`, `AuthenticationFailed`, `NetworkNotFound`, `NoAddress`,
  `Timeout` or `ConnectionFailed`.
- If hopd cannot send the Wi-Fi request or learn its outcome, it exits with failure, and systemd
  restarts it Idle, as described below.

### Service

- A Wi-Fi attempt gets 60 seconds. A configurator must finish the TLS handshake within 10 seconds
  and may then stay silent for up to 90 seconds.
- Closing setup writes `/var/lib/hop/configured` and exits with success. The unit's
  `ConditionPathExists=!/var/lib/hop/configured` keeps hopd from starting on later boots.
- After a failure exit, systemd restarts hopd 10 seconds later, at most five times in ten
  minutes. hopd starts Idle again, so an attempt in progress is lost and the configurator
  starts a new one.

## The configurator

The configurator has two layers. The core in `lib/`, the `hop_configurator` CMake target, runs
the protocol over any packet channel and uses no Linux API. The Linux application in
`configurator/` adds a BlueZ scanner, an L2CAP transport and a Qt window.

### What a configurator must do

Any client of the protocol, on any platform, follows these rules. The configurator core
implements them in `hop::configurator::run_attempt()`.

1. Open a link and finish the TLS handshake. Start every link with **GetStatus**, so that a lost
   link costs only a reconnect.
2. On **Idle**, or on a failed **Result** from an earlier attempt, send **Configure** with a new
   random 64-bit attempt ID. Random IDs do not collide between configurators, and a device
   rejects an ID that has already failed.
3. On **Accepted** or **Progress**, keep reading. Only a **Result** ends the attempt.
4. On a successful **Result**, from this attempt or an earlier one, send **Acknowledge** with its
   attempt ID. Then wait for the device to hang up before closing the link: the Acknowledge gets
   no reply, and closing first could lose it.
5. If the link drops, open a new one and start again at step 1. The device keeps its state, so
   the configurator picks up wherever the device has got to.
6. On **Error**, stop. The device refused without trying.

A status check follows the same rules without step 2. It reports Idle or Progress as it finds
them, and it still acknowledges a success, because the configurator now knows of it.

### Writing a configurator for another platform

Build the core directly from `lib/` with CMake 3.20+, C11, C++20, POSIX file I/O,
threads and OpenSSL 3. The build host needs zcbor 0.9.3. This build skips systemd,
BlueZ, Qt and the daemon.
With zcbor on your PATH, run these commands from the repository root.

```sh
cmake -S lib -B build-core -DBUILD_TESTING=OFF
cmake --build build-core
```

To run the core tests, configure with `-DBUILD_TESTING=ON` and GoogleTest installed,
rebuild and run `ctest --test-dir build-core --output-on-failure`.

A CMake application can include the core directly. Given a checkout at `vendor/hop`
and an existing application target called `my_client`, use

```cmake
add_subdirectory(vendor/hop/lib hop-core)
target_link_libraries(my_client PRIVATE hop_configurator)
```

Implement two interfaces with the platform's Bluetooth stack.

| Interface | Header | What it does |
| --- | --- | --- |
| `Transport` | `hop/configurator/transport.hpp` | A connected channel that carries one message per packet. It sends a packet, waits for one with a timeout, and reports its packet sizes. Errors are negative errno values, with `-ECONNRESET` when the device closes the channel. |
| `ChannelOpener` | `hop/configurator/channel_opener.hpp` | Finds the device that advertises `HOP-<device ID>`, opens an LE L2CAP connection-oriented channel to PSM `0x0080` without pairing, and returns it as a `Transport`. Several attempts may call it at once, so it must be thread-safe. |

`L2CAP_PSM` and `LOCAL_NAME_PREFIX` are in `hop/transport/ble/`. Everything above the raw
channel comes from the core:

| API | Header | What it does |
| --- | --- | --- |
| `make_connect()` | `hop/configurator/channel_opener.hpp` | Wraps an opener and one device's ID and key into a `Connect` that opens a link and runs the TLS handshake over it. |
| `run_attempt()` | `hop/configurator/attempt.hpp` | Follows the rules above until the attempt ends, with reconnects, and returns an `AttemptOutcome`: `Succeeded`, `Failed`, `Rejected` or `Unreachable`. |
| `check_status()` | `hop/configurator/attempt.hpp` | Does the same without sending a network, and can also return `Free` or `InProgress`. |
| `AttemptQueue` | `hop/configurator/queue.hpp` | Runs attempts and checks for many devices on worker threads and reports their stages and outcomes through callbacks. |
| `make_entry()`, `check_entries()` | `hop/configurator/inventory.hpp` | Read a device ID and key as typed, and find invalid, duplicate or repeated entries. |
| `WifiCredentials` | `hop/wifi/credentials.hpp` | The SSID, the passphrase and the security mode, with the checks hopd applies too. |

`run_attempt()` and `check_status()` block, so a user interface calls them off its main thread
or through `AttemptQueue`. A stop token ends them early. One attempt looks like this:

```cpp
#include "hop/configurator/attempt.hpp"
#include "hop/configurator/channel_opener.hpp"
#include "hop/configurator/inventory.hpp"

using namespace hop::configurator;

PlatformOpener opener; // Implements ChannelOpener.
const InventoryEntry entry = make_entry("3F9A12C4", key_hex);
const Connect connect =
    make_connect(opener, {*entry.device_id, *entry.psk}, std::chrono::seconds(10));

const hop::wifi::WifiCredentials wifi("Office", passphrase, hop::wifi::PersonalSecurity::Wpa2Wpa3);
const AttemptOutcome outcome = run_attempt(
    connect, wifi, [](AttemptStage stage) { /* Show the stage. */ }, stop_source.get_token());
```

The end-to-end tests in `tests/end_to_end/` drive the core this way against hopd's own parts, so
they show a complete client without Bluetooth.

### The Linux configurator

The Linux application implements `ChannelOpener` as `BluezChannelOpener`. It finds devices with
`BluezScanner` over BlueZ's D-Bus API and connects with `L2capTransport`, a kernel L2CAP socket.
After each channel closes, it asks BlueZ to drop the BLE link, because BlueZ would otherwise keep
it open and the device would seem in range. The window keeps one `AttemptQueue` and shows each
device as a table row.

Install it from its package, as described in [Install the configurator](#install-the-configurator),
and start **HOP Configurator** from the application menu. A build tree runs it as
`build/configurator/hop-configurator`.

1. Click **Open inventory…** to load a CSV file whose first line is `device_id,psk`. Each further
   line holds a device ID and its key as 64 hex digits. Or click **Add device** and type both
   into the new row.
2. Devices in range show a green dot. The scanner also adds any `HOP-` device it hears, without a
   key. A device that stops advertising turns grey and keeps its row.
3. Enter the target network: its SSID, its passphrase, and **WPA2/WPA3** or **WPA3 only**.
4. Click **Start** on a row, or **Start all**. Attempts run one at a time and show Connecting and
   Provisioning, then Configured or the reason for a failure. Hover over a status to read all of
   it.
5. **Retry** starts a failed device again. The pulse button asks a device what it is doing
   without sending the network. **Cancel all** stops the running and waiting attempts. The trash
   button removes a row with its typed key and outcome.

## Build

hopd needs CMake 3.20 or newer, C11 and C++20 compilers, pkg-config, libsystemd, OpenSSL 3 and the
NetworkManager headers from libnm-dev. The tests need GoogleTest and Python 3. The configurator
needs Qt 6 Widgets, and the Qt SVG image plugin at run time to draw its icons.

On Ubuntu 24.04:

```sh
sudo apt install build-essential cmake pkg-config libsystemd-dev libssl-dev libnm-dev \
    libgtest-dev python3-venv qt6-base-dev libqt6svg6
```

zcbor 0.9.3 generates the message codec, and the tests check the schema with cddl-verifier.
Install both into a virtual environment once:

```sh
python3 -m venv .local/cddl
.local/cddl/bin/pip install zcbor==0.9.3 cddl-verifier cbor2==5.6.5
```

With that environment active, build and test hopd alone:

```sh
. .local/cddl/bin/activate
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Add `-DHOP_BUILD_LINUX_CONFIGURATOR=ON` to the first `cmake` call to build the configurator, its
tests and the end-to-end tests too. Add `-DHOP_BUILD_DAEMON=OFF` as well to build only the
configurator, which then needs neither hopd nor `libnm-dev`. Without an active environment, pass
`-DZCBOR_EXECUTABLE=<venv>/bin/zcbor -DPython3_EXECUTABLE=<venv>/bin/python` instead.

Set `HOP_LOG_LEVEL` to `debug`, `info`, `notice`, `warning` or `err` to choose how much the
programs log. The default is `info`. Under systemd, hopd logs to the journal.

## Install the configurator

Operators install the configurator as a Debian package. Build the package on the release the
operators use, because it depends on that release's Qt, libsystemd and OpenSSL. With the zcbor
environment active:

```sh
cmake -S . -B build-deb -DCMAKE_BUILD_TYPE=Release -DHOP_BUILD_DAEMON=OFF \
    -DHOP_BUILD_LINUX_CONFIGURATOR=ON -DBUILD_TESTING=OFF
cmake --build build-deb
(cd build-deb && cpack -G DEB)
```

This makes `build-deb/hop-configurator_0.1.0_amd64.deb`. It holds only the configurator, its menu
entry and its icon. Install it on an operator's machine:

```sh
sudo apt install ./hop-configurator_0.1.0_amd64.deb
```

apt also installs the Qt libraries, the Qt SVG plugin and BlueZ. `sudo apt remove
hop-configurator` removes the configurator again.

## Install on the device

For a Raspberry Pi 3 Model B+, [hop-yocto](https://github.com/TheRedRover/hop-yocto)
provides a Yocto image with `hopd` preinstalled. Its `scripts/flash-sd` tool writes the
device ID and key to the card and records them in the configurator's inventory.

On a Debian-based device, build hopd there as above, without the configurator and Qt,
and install it:

```sh
sudo cmake --install build
sudo mkdir -p /etc/hop
echo 3F9A12C4 | sudo tee /etc/hop/device-id
sudo sh -c 'umask 077 && openssl rand -hex 32 > /etc/hop/psk'
sudo systemctl daemon-reload
sudo systemctl enable --now hopd
journalctl -u hopd -f
```

This installs `/usr/local/bin/hopd` and `/usr/local/lib/systemd/system/hopd.service`. Choose
your own device ID, and add it with the key from `/etc/hop/psk` to the inventory file. To offer
setup again after a success, delete the flag and start the service:

```sh
sudo rm /var/lib/hop/configured
sudo systemctl start hopd
```

## Tests

`ctest` runs every suite without Bluetooth, Wi-Fi or root:

- **Unit tests** cover the message codec, validation, the TLS session, hopd's state machine and
  connection, and the configurator's attempts, queue and device table.
- **D-Bus fakes** stand in for BlueZ and NetworkManager on private socket pairs, so hopd's
  advertisement, Wi-Fi and profile cleanup and the configurator's scanner make real sd-bus calls.
- **End-to-end tests** connect the configurator core to hopd's connection, controller and Wi-Fi
  code over a socket pair, with the NetworkManager fake. They cover a success, a wrong
  passphrase, a link lost while joining and a wrong key.

### Hardware tests

In manual tests, the Linux configurator sent Wi-Fi credentials over BLE and a Raspberry Pi
3 Model B+ joined the network on both of these images:

- **HOP Yocto 5.0 (Scarthgap)** with the debug overlay (`kas/hop.yml:kas/debug.yml`).
- **Debian 13** on both WPA2/WPA3 mixed-mode and WPA3-only networks.

## API documentation and diagrams

Install Doxygen and Graphviz. Doxygen reads the C++ sources directly,
so you can browse the code without building HOP. Graphviz renders the class, collaboration
and call graphs as SVG.

```sh
doxygen docs/Doxyfile
```

Open `build-docs/html/index.html` in a browser. The home page describes how to port
the configurator and links to the core interfaces and device-side classes.
Edit [docs/main.dox](docs/main.dox) to update the map.

## Test coverage

Complete the [build prerequisites](#build) first. Use GCC and its matching `gcov`.
Install gcovr once with `.local/cddl/bin/pip install gcovr`.

```sh
. .local/cddl/bin/activate
cmake -S . -B build-coverage -DHOP_BUILD_LINUX_CONFIGURATOR=ON \
    -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ \
    -DCMAKE_C_FLAGS=--coverage -DCMAKE_CXX_FLAGS="--coverage -O0 -g1"
cmake --build build-coverage --parallel 4
find build-coverage -name '*.gcda' -delete
ctest --test-dir build-coverage --output-on-failure
mkdir -p build-coverage/report
gcovr --root . --filter '^(lib/(include|src)|daemon/src|configurator/src)/' \
    --html-details build-coverage/report/index.html --print-summary build-coverage
```

Open `build-coverage/report/index.html` in a browser.

Clearing the counters before each run prevents earlier runs from inflating the results.
The report includes production code and headers, including the GUI. It excludes test
fixtures and generated code. The automated tests run without radios, so manual hardware
checks do not contribute to these numbers. Git ignores both output trees via `/build-*/`.

## Known limitations

- **The advertisement carries no state.** A device that joined Wi-Fi but never got its
  Acknowledge, for example because the configurator closed mid-attempt, still advertises and
  looks ready. **Start** or a status check then acknowledges that earlier success without
  sending the network again. The device stays on the network it joined, even if the form names
  another one.
- **A wrong passphrase and a weak signal look alike.** When the device sees a protected network
  but cannot join it within 25 seconds, NetworkManager assumes a wrong passphrase and asks for
  another one. hopd reports that as `AuthenticationFailed`, so a weak signal or a driver problem
  can get it too. On a WPA3-only network this timeout is the only sign of a wrong passphrase, so
  the report takes about 25 seconds.
- **Cancelling stops only the laptop.** A device that has accepted a Configure finishes joining,
  and the next attempt or status check learns the outcome.
- **A device that goes is seen late.** The scanner follows BlueZ, which forgets a device about
  half a minute after it stops advertising.
- **One configurator per device at a time.** Another one is turned away until the first hangs up.
- **Changing the network after setup** takes deleting the completion flag on the device, as
  shown above.
- **The configurator runs on Linux only.** Its core in `lib/` is portable, but only the BlueZ
  scanner and the L2CAP transport exist.
- **The configurator's package fits one release.** It depends on the libraries of the Debian or
  Ubuntu release it was built on, so each release the operators use needs its own build.

## Message schema

[`lib/protocol/messages.cddl`](lib/protocol/messages.cddl) defines the messages on the wire.
zcbor turns it into a C encoder and decoder in `build/lib/generated/`, and
`hop::provisioning` wraps them in C++ types.

Keep the schema within what zcbor 0.9.3 supports:

- zcbor checks `.size` only where a type is defined, so give each length limit its own type,
  as `ssid` and the passphrases do.
- The decoder expects map keys in schema order, so keep every map sorted by key. CDDL alone
  does not require this, so the tests check the encoded bytes.

## Contributing

[`AGENTS.md`](AGENTS.md) describes the code style, comments and commit messages. Before a commit,
build, run the tests, check formatting and lint the files you changed:

```sh
cmake --build build
ctest --test-dir build
git ls-files '*.cpp' '*.hpp' | xargs clang-format --dry-run --Werror
clang-tidy -p build <file>...
```

## License

HOP is available under the [MIT License](LICENSE).
