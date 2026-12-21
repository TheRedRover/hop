# HOP design

This living document records the design decisions, their trade-offs and
what has been verified. Update it with each decision. Mark anything not yet
run on real hardware as **unverified**.

## Problem and constraints

A facilities technician provisions a headless Linux device with Wi-Fi
settings from a laptop. The two peers share no network and have no internet
access at the start. The device must connect to a real WPA2/WPA3-Personal network.
Credentials never cross the air in plaintext. The technician needs a GUI, a
definite result per device and a retry path, with no shell.

## Decisions

### D1. BLE for setup, Wi-Fi station mode for operation

The setup channel stays up while the device's only Wi-Fi radio connects to the
target network, so the laptop sees progress and failure reasons. The laptop
keeps its own network or stays offline.

Trade-offs: both peers need BLE. A device SoftAP would work on Wi-Fi-only
boards but loses the feedback path when the radio switches to station mode.
SoftAP remains a documented alternative behind the same session layer.

### D2. Per-device setup secret, no Bluetooth pairing

Each device holds a unique 32-byte random setup secret, staged securely
before deployment. The laptop imports `device_id,setup_secret` rows from a
protected CSV or manual entry. The advertised device ID is only a discovery
hint.

BLE link encryption (AES-CCM) is sound, but pairing does not authenticate a
display-less device well:

- Just Works has no protection against an active man in the middle.
- Numeric Comparison needs a display on both peers.
- Passkey Entry with a static per-device code is 20 bits. An active attacker
  can learn it bit by bit in one aborted attempt, so the specification forbids
  reusing it.
- LE Secure Connections OOB pairing fits the idea of a per-device key, but
  BlueZ exposes LE OOB only through the management API and Qt does not support
  it.

Pairing also authenticates the link, not the operator. It relies on OS dialogs
and bond storage outside the daemon's control. HOP therefore authenticates at
the application layer and never relies on pairing.

Trade-offs: the CSV is bearer material. Whoever copies it can impersonate
either peer for the listed devices. Possession of the secret does not identify
an individual technician.

### D3. TLS 1.3 with an external PSK (OpenSSL)

Both peers run a standard TLS 1.3 handshake keyed by the setup secret:

- PSK identity: device ID. PSK: the 32-byte setup secret.
- TLS 1.3 only, `TLS_AES_128_GCM_SHA256`, PSK with (EC)DHE key exchange.
- No certificates, no session tickets, no resumption, no 0-RTT.
- A handshake without the matching PSK fails. There is no plaintext fallback.
- Wi-Fi settings are sent only after the handshake completes, as encrypted
  application records. The protocol messages in
  [messages.cddl](protocol/messages.cddl) travel only inside the session.

OpenSSL is maintained, available on Ubuntu and in Yocto core, and needs no
custom cryptography. Noise `NNpsk0` was the alternative. It is smaller but
needs a less widely packaged library.

**Verified (single process, OpenSSL 3.0.13, Ubuntu 24.04):** the handshake
completes in three flights totalling 561 bytes (272, 225, 64). A one-bit
different secret fails at the first flight with `binder does not verify`. An
application record adds about 22 bytes. Integration notes:
`BIO_set_mem_eof_return(bio, -1)` for memory BIOs, and call `SSL_get_error`
right after the failing call.

**Unverified:** that the key exchange actually uses ECDHE, and the OpenSSL
version on the target image.

### D4. Transport: L2CAP connection-oriented channel

The device advertises `HOP-<device ID>` through BlueZ and listens on an LE
L2CAP CoC socket with a fixed dynamic PSM. The kernel provides segmentation,
ordering, credit-based flow control and disconnect detection, so OpenSSL can
use the socket directly. One accepted connection is the single active writer.

`SOCK_SEQPACKET` keeps packet boundaries. Reads must use a buffer of at least
the channel MTU, or the rest of the packet is lost. The socket requests
`BT_SECURITY_LOW` so the kernel never starts pairing.

A packet may not exceed the peer's MTU, 672 bytes by default and at least 23.
TLS handshake flights can: OpenSSL 3.5 adds a hybrid ML-KEM key share by
default, and its ClientHello grows to 1507 bytes, against 272 with OpenSSL 3.0.
TLS is a byte stream, so each side splits its output to the peer's send MTU
(`BT_SNDMTU`) and the receiver joins the pieces.

A Linux client must bind its socket to an LE address type before `connect()`.
The kernel picks the framing from the source address: an unbound socket opens
the channel but sends packets without the SDU length field, and the device
drops the channel.

The PSM is fixed at `0x80`, the first dynamic LE PSM, and shared through
`libhop`. Publishing a dynamic PSM would need a GATT service and a lookup
before every connection, only to avoid a clash with other L2CAP listeners, and
the device runs none. If `0x80` is taken, `hopd` exits with `EADDRINUSE`.
Revisit this if the GATT fallback is ever built.

The advertisement is a connectable `ADV_IND` with the General Discoverable flag
and the local name `HOP-<device ID>` in the scan response. BlueZ sets the flag
for this advertisement only, without making the adapter discoverable. It
advertises every 1.28 s: BlueZ 5.72 ignores per-advertisement intervals unless
it runs in experimental mode, so a shorter interval would have to come from
`main.conf` on the device.

**Verified (Ubuntu 24.04 laptop, kernel 6.8, BlueZ 5.72):** a normal user can
bind and listen on PSM `0x80` and register the advertisement. btmon shows the
packet above, and a Pixel running nRF Connect finds the device and connects
without pairing.

**Verified (Raspberry Pi 3B+, Raspberry Pi OS Trixie, kernel 6.18, BlueZ
5.82, as the client):** the Pi connects to `hopd` on the laptop over LE CoC
without pairing, and 1-, 5- and 15-byte packets come back unchanged. `hopd`
sees each disconnect and accepts the next connection.

**Known issue:** after a malformed packet the laptop kernel closes the channel,
but the accepted socket reports neither data nor a hangup. The dead connection
then blocks every later configurator. `hopd` therefore closes a connection
whose TLS handshake has not finished 10 s after it was accepted, or that has
sent and received nothing for 90 s once authenticated. The idle limit outlasts
the 60 s Wi-Fi attempt, during which the configurator waits silently for the
result.

**Verified (`hopd` on the Pi, `hop-cli` on the laptop):** a full attempt
over LE CoC without pairing. `GetResult` before any attempt gets
`UnknownAttempt`. A wrong passphrase ends in `AuthenticationFailed`, and the
same attempt ID again gets `AttemptAlreadyCompleted`. The right passphrase
ends in success, `GetResult` after reconnecting returns it, and `Acknowledge`
saves `Completed` and stops `hopd`.

**Fallback, if LE CoC ever fails on a target:** one custom GATT service with a
write characteristic and an indicate-and-read path. BlueZ long writes and long
reads carry values up to 512 bytes, which fits every TLS flight.

### D5. Device state model

The daemon handles one event at a time on a single thread. The logic is split
in two:

- `provisioning::StateMachine` decides. For the current state and one event it
  returns the next state, a reply and an effect: start Wi-Fi or complete setup.
  It does no I/O, so tests cover the whole table without D-Bus or sockets.
- `provisioning::Controller` executes. It enters the next state, sends the
  reply and only then runs the effect. It makes no decisions of its own.

Attempts live only in memory.

```text
              Configure(new ID)          Wi-Fi OK             Acknowledge
    Idle ─────────────────────► Starting ─────────► Configured ──────────► Completed
                                 │  ▲
                     Wi-Fi error │  │ Configure(new ID)
                                 ▼  │
                                Failed
```

| State | Configure(id) | GetResult(id) | Acknowledge(id) | Wi-Fi done |
|---|---|---|---|---|
| Idle | Start the attempt | UnknownAttempt | Ignore | Ignore |
| Failed | Start the attempt; same ID: AttemptAlreadyCompleted | Its failure | Ignore | Ignore |
| Starting | AttemptActive | Progress | Ignore | Enter Configured or Failed, send Result |
| Configured | ConfigurationClosed | Success | Enter Completed, close setup | Ignore |
| Completed | ConfigurationClosed | ConfigurationClosed | Ignore | Ignore |

Invalid credentials get `InvalidCredentials` in Idle and Failed. A GetResult
or Acknowledge with another attempt ID gets `UnknownAttempt` or is ignored.

- The device remembers only the outcome of the latest attempt, and only while
  `hopd` runs.
- `hopd` accepts one BLE connection at a time. The final Result goes to the
  session that last received Accepted or Progress for the attempt. A
  configurator that lost the connection reconnects and asks with GetResult.
- A restart of `hopd` or the Pi loses the attempt in progress. GetResult then
  gets `UnknownAttempt`, and the technician sends Configure again. This is safe
  because the candidate profile stays in NetworkManager's memory until it
  works (D6): a reboot drops it, and a restarted `hopd` deletes it.
- After the matching Acknowledge, `hopd` creates the empty file `configured`
  in its systemd `StateDirectory`, syncs the directory and exits successfully.
  On later starts the file means setup is closed, and `hopd` exits without
  starting BLE. Deleting the file reopens setup and keeps the saved Wi-Fi
  profile.

Restart recovery was dropped on purpose. Saving every transition and
reconciling the state file with NetworkManager at startup cost about a thousand
lines of code and tests for a rare case whose answer is a retry.

**Known limitation:** a reboot after success but before Acknowledge reopens
setup with the profile already saved. A retry with the same SSID saves a second
profile for that network.

**Planned (A.4):** close setup on its own when `Configured` is not acknowledged
within a recovery window.

### D6. Wi-Fi activation through NetworkManager

- Use the NetworkManager D-Bus API. Never put secrets in command lines,
  environment variables or logs.
- Create an in-memory candidate profile bound to the Wi-Fi interface, with a
  fresh UUID and the user data `hop.owner=hopd`.
- Report success only when the device reaches `ACTIVATED` and its
  `ActiveConnection` is the activation this attempt started. The profile sets
  `ipv4.may-fail` to false, so activation implies an IPv4 address.
- Write the profile to disk before reporting success. Delete the candidate on
  failure and keep the previous working profile. Report a failure only after
  NetworkManager has confirmed the delete, so no candidate is left behind once
  the failure is reported. If the delete fails, the outcome is unknown and
  `hopd` exits with a failure (D7).
- Map device state reasons to result codes. Use `AssociationFailed` when the
  cause is ambiguous. Bound every attempt with a 60 s timeout.
- At startup, delete unsaved profiles that carry the `hopd` mark. They remain
  only when `hopd` stopped during an attempt, and a candidate stuck in
  `NEED_AUTH` would keep the device off its previous network. Saved profiles
  are never touched.

A wrong password does not fail the device. Without a secret agent,
NetworkManager moves to `NEED_AUTH` ("asking for new secrets") after about
25 s and stays there. `NEED_AUTH` also appears for a few milliseconds at the
start of every attempt, while NetworkManager loads the stored secret. So the
adapter reports `AuthenticationFailed` when `NEED_AUTH` lasts longer than 2 s.
A missing network fails the device with `SSID_NOT_FOUND`, which maps to
`NetworkNotFound`.

**Known limitation:** a radio authentication timeout also ends in `NEED_AUTH`,
so it is reported as `AuthenticationFailed`. The 25 s delay before a wrong
password is reported could shrink by watching wpa_supplicant's own D-Bus
signals, at the cost of a second dependency.

**Verified on an earlier adapter (Raspberry Pi 3B+, Trixie, NetworkManager
1.52, WPA3-SAE on 2.4 GHz):** the scenario script passed seven scenarios,
including restart recovery, in three runs in a row. A correct password
connected in 2-6 s. A wrong password was reported in 25-38 s. No candidate
profile was left behind. The adapter has since dropped restart recovery,
simplified the success check and gained the startup cleanup.
`scripts/pi-wifi-scenarios.sh` now covers success, a wrong password and a
missing network, and needs a new run. `docs/pi-verification.md` lists the
remaining checks. Tests against a fake NetworkManager over a private D-Bus
connection cover the same paths.

**Hardware note:** with the stock 1.4 GHz clock and the network on a 5 GHz DFS
channel, the Pi reported undervoltage, timed out on authentication and once
reset itself. Limiting the CPU to 1 GHz and the access point to 2.4 GHz made
the runs stable.

### D7. Daemon process and fatal errors

`hopd` runs one sd-event loop from libsystemd on a single thread. D-Bus, BLE
sockets and timers attach to it as event sources, so handlers never run in
parallel and each event is handled completely before the next.

- SIGTERM and SIGINT stop the loop with a success status through
  `sd_event_set_signal_exit()`, which needs libsystemd 252 (Debian 12,
  Raspberry Pi OS Bookworm). The test Pi runs Trixie with libsystemd 257.
- `hopd` reports `READY=1` to systemd once the loop is set up.
- The Wi-Fi adapter reports each outcome on the loop, never from inside
  `start_async()`. If a request cannot be sent at all, the call returns
  `false` and no callback follows.

Errors that leave the daemon unable to work stop it with a failure status:

- the outcome of a Wi-Fi attempt is unknown, for example because the candidate
  cannot be deleted;
- a Wi-Fi request cannot be sent, for example because memory ran out;
- the completion flag cannot be created;
- the Wi-Fi profiles cannot be listed for the startup cleanup;
- the system bus disconnects. Without it `hopd` reaches neither
  NetworkManager nor BlueZ.

A restart loses the attempt in progress (D5), and the next start deletes the
candidate it left behind (D6). The systemd unit restarts `hopd` with
`Restart=on-failure`. Its start limit stops a daemon that keeps failing.

## Protocol codes

Shared by both peers in `lib/include/hop/provisioning/`. Unknown values must be
handled: an unknown stage counts as ongoing work and an unknown result as a
generic failure.

| Result code | Meaning | Error code | Meaning |
|---|---|---|---|
| 1 | Interrupted | 1 | InvalidCredentials |
| 2 | AuthenticationFailed | 2 | AttemptActive |
| 3 | NetworkNotFound | 3 | AttemptAlreadyCompleted |
| 4 | NoAddress | 4 | ConfigurationClosed |
| 5 | Timeout | 5 | Unused |
| 6 | AssociationFailed | 6 | UnknownAttempt |

Progress stages: 1 Connecting. It lasts until the result and includes getting
an IP address. Finer stages would not change what the technician does, and a
newer device can still add them because an unknown stage counts as ongoing
work.

## Plan

- A. Simplify the daemon:
  - A.1 Shared codes (done).
  - A.2 State file format (done, later removed: attempts live in memory).
  - A.3 Provisioning machine and controller (done).
  - A.4 Recovery window: close setup on its own when `Configured` is not
    acknowledged in time.
  - A.5 Documentation.
- B. End-to-end risk check:
  - B.1 sd-event main loop (done).
  - B.2 Advertising and an L2CAP echo test between the laptop and the Pi
    (done). One connection at a time, so replies always reach the configurator
    that is connected.
  - B.3 NetworkManager adapter, and the controller wired into `main` (done):
    - `start_async()` creates and activates the profile.
    - Delete the profile of a failed or interrupted attempt.
    - `main` runs the controller with a real `Service` that stops the loop
      with the matching status. If the outcome of an attempt is unknown,
      `hopd` exits with a failure.
    - Log events and state transitions, never credentials.
  - B.4 Minimal CLI client (done): `hop-cli` on a portable core. The core
    talks to any `Transport`; Linux provides an L2CAP socket, and another
    platform such as Android would provide its own. Plaintext until C: no
    encryption or authentication yet.
- C. TLS-PSK session in `libhop`, with tests for a wrong secret, a stranger,
  tampering and a new session after reconnecting. Add a secret type that wipes
  itself with `OPENSSL_cleanse`, and use it for Wi-Fi passwords, decoded
  message buffers and session keys. Close a connection whose handshake or
  next request does not arrive in time, so a silent or dead connection cannot
  block other configurators.
- D. Configurator: queue, CSV import, per-row result and retry. The UI stack is
  still open.
- E. Raspberry Pi deployment, systemd unit, evidence, README, architecture
  writeup and the 200-device scenario. The unit uses `Type=notify`,
  `Restart=on-failure` and a `StateDirectory` for the completion flag. Set the
  Wi-Fi country, or Raspberry Pi OS keeps Wi-Fi and Bluetooth blocked by
  rfkill. Install from a script on a pinned Raspberry Pi OS image.
- F. Optional: a Yocto image with `hopd`, the unit and the radio settings
  built in, so the device can be reproduced without manual setup.

## Open questions

- UI stack for the configurator. Candidate: C++ with Qt6 Widgets, sharing
  `libhop` and OpenSSL.
- A disposable test access point. The Pi is reachable over Ethernet, so Wi-Fi
  tests never cut the development session.
