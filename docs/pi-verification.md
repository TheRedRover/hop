# Raspberry Pi verification

All checks below are pending on hardware. Record the commit, Pi model, OS,
NetworkManager version, Wi-Fi adapter, security mode and result for each run.
Keep credentials, setup secrets and session keys out of logs and screenshots.

Use a dedicated Pi with one Wi-Fi adapter, an Ethernet or console session
and a test network. Send BLE requests only to the Pi. Record the UUIDs of
existing profiles before testing. Keep a working fallback profile available.

## NetworkManager adapter

Stop `hopd` for these checks. Run from the repository root on the Pi with
permission to manage NetworkManager. Replace the sample SSID and file path.
The file must contain the test passphrase on its first line.

```sh
nmcli --version
nmcli -f UUID,TYPE,DEVICE connection show
scripts/pi-wifi-scenarios.sh "Lab network" wpa2 /path/to/passphrase-file
```

- [ ] Repeat on WPA3-only with `wpa3`. Expect three passing rows per run.
      Success requires the test UUID to be active. A wrong password should
      give `AuthenticationFailed`, a missing SSID `NetworkNotFound`.
      Both failed candidates must be gone before the tool returns.
- [ ] Compare the profile list before and after each run. The script removes
      its own test UUIDs after checking them. Existing profiles must survive.

## End-to-end setup

Run `hopd` on the Pi and use `hop-cli` on the laptop. For each independent
case start with setup open. The completion flag is `$STATE_DIRECTORY/configured`
in the daemon's environment. An old `state` record is ignored. Use a fresh
attempt ID for each retry. Leave acknowledgement until the last check.

- [ ] **Target network.** With another saved network in range, provision the
      test SSID. On success check the actual SSID with `iw dev wlan0 link`,
      the active profile with `nmcli -f UUID,DEVICE connection show --active`
      and the address with `ip -4 address show dev wlan0 scope global`.
      Substitute the Pi's interface name. Check that the address belongs to
      the test subnet. Repeat with a different SSID and a fresh profile UUID
      after restarting setup. The daemon no longer reads back the AP SSID.
- [ ] **Security mode.** Provision once with `wpa2` and once with `wpa3`.
      For each successful attempt, check the saved profile using
      `nmcli -g 802-11-wireless-security.key-mgmt connection show uuid "$UUID"`.
      Expect `wpa-psk` for compatible mode and `sae` for WPA3-only mode.
- [ ] **IPv4 required.** Disable DHCPv4 on an isolated test AP with no cached
      lease. Try with IPv6 available as well. Expect no success, even with
      only a link-local address. Expect `NoAddress` or `Timeout` and removal
      of the candidate. Restore DHCPv4 and retry. The daemon relies only on
      [ipv4.may-fail](https://networkmanager.pages.freedesktop.org/NetworkManager/NetworkManager/settings-ipv4.html)
      being false, so `ACTIVATED` implies an IPv4 address.
      Any success without the expected IPv4 address blocks the demo.
- [ ] **Connection changes.** Switch to the fallback profile or disconnect
      while connecting. Repeat just after `ACTIVATED`, during verification.
      Check the order of device signals and the `Update2` call. If the device
      disconnects during verification or the final `ActiveConnection` points
      elsewhere, the candidate must not be saved or reported as successful.
      The fallback profile must remain intact.
- [ ] **Reply order.** In the daemon debug log, check that `send accepted`
      precedes `start Wi-Fi` for the same attempt ID. A rejected request must
      never start Wi-Fi.
- [ ] **Lost BLE session.** Disconnect the laptop after `Accepted`. Reconnect
      with `get-result` and the same ID. Expect progress followed by the final
      result, or the final result alone, without a second activation. A query
      for a different ID must get only `UnknownAttempt`.
- [ ] **Daemon crash.** Stop the process during association and again while
      NetworkManager waits for a new password. After restart expect open setup
      and `UnknownAttempt`. The log should show "Deleted a Wi-Fi candidate left
      by an earlier run", and `nmcli -f NAME,UUID,FILENAME connection show`
      should list no memory-only HOP profile. Expect no stuck `NEED_AUTH` and no
      blocked retry. Record whether the previous network reconnects. Saved
      profiles, including the one hopd saved, must survive the cleanup.
- [ ] **Pi reboot.** Reboot during an attempt. The temporary profile should
      disappear and the previous saved profile should remain. Retry over BLE.
- [ ] **Before acknowledgement.** After success, verify the Wi-Fi profile is
      saved and the flag is absent. A wrong ID must not close setup. Reboot
      before the matching ACK. Wi-Fi should reconnect and BLE should reopen.
      The old attempt must be unknown. Check for duplicate saved profiles
      after a retry with the same SSID.
- [ ] **After acknowledgement.** Send the matching ACK after success. Verify
      the empty flag, successful daemon exit and disappearance of the BLE
      advertisement. Reboot and confirm Wi-Fi reconnects with setup closed.
      On the test Pi, removing just the flag and restarting the service
      should reopen setup while preserving the saved Wi-Fi profile.
