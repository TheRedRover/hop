#!/usr/bin/env bash
# Read-only checks. Do not print device addresses, SSIDs or connection names.
set -u
adapter=${1:-hci0}
[[ $adapter =~ ^hci[0-9]+$ ]] || { echo "Expected hciN" >&2; exit 2; }
status=0
for dev in /sys/class/net/*; do
    [[ -e "$dev/phy80211" || -d "$dev/wireless" ]] || continue
    echo "Wi-Fi ${dev##*/} link state: $(<"$dev/operstate")"
done
nmcli -t -f DEVICE,TYPE,STATE device status || status=2

property() {
    busctl --system --timeout=5s get-property org.bluez "/org/bluez/$adapter" "org.bluez.$1" "$2"
}
powered=$(property Adapter1 Powered) || exit 2
roles=$(property Adapter1 Roles) || exit 2
echo "$adapter powered: $powered"
echo "Roles: $roles"
available=$(property LEAdvertisingManager1 SupportedInstances) || exit 2
active=$(property LEAdvertisingManager1 ActiveInstances) || exit 2
echo "Advertising slots available: ${available##* } (active: ${active##* })"
interfaces=$(busctl --system --timeout=5s introspect org.bluez "/org/bluez/$adapter") || exit 2
if grep -Eq '^org[.]bluez[.]GattManager1[[:space:]]' <<< "$interfaces"; then
    echo "GATT manager present"
else
    echo "GATT manager missing"
    exit 1
fi
[[ $powered == 'b true' && $roles == *'"peripheral"'* && ${available##* } -gt 0 ]] || exit 1
echo "Peripheral prerequisites detected. Live advertising and GATT exchange still need testing."
exit "$status"
