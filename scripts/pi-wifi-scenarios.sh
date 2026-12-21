#!/usr/bin/env bash
# Run the Wi-Fi scenarios of the NetworkManager adapter on a real device and print a table.
#
#   scripts/pi-wifi-scenarios.sh SSID wpa2|wpa3 PASSPHRASE_FILE [hop-wifi-check]
#
# This reconfigures the Wi-Fi interface. Run it over Ethernet or a console, never over the Wi-Fi
# connection it changes. It needs permission to manage NetworkManager and deletes only the
# profiles it created, by their UUIDs. The passphrase is read from the file and never printed.
set -u

ssid=${1:-}
mode=${2:-}
passphrase_file=${3:-}
tool=${4:-build/hop-wifi-check}
missing_ssid="hop-missing-$RANDOM"

if [[ -z $ssid || ! $mode =~ ^wpa[23]$ || ! -r $passphrase_file || ! -x $tool ]]; then
    echo "usage: $0 SSID wpa2|wpa3 PASSPHRASE_FILE [hop-wifi-check]" >&2
    exit 2
fi

wrong_passphrase_file=$(mktemp) || exit 1
trap 'rm -f "$wrong_passphrase_file"' EXIT
echo "hop-wrong-passphrase-$RANDOM" > "$wrong_passphrase_file"

failures=0
printf '%-36s %-22s %-22s %7s %s\n' Scenario Expected Outcome Seconds Profile

# Give each scenario its own UUID so cleanup cannot select a profile by SSID.
run() {
    local name=$1 expected=$2 network=$3 file=$4
    local uuid outcome profiles active began=$SECONDS profile=gone verdict=PASS
    read -r uuid < /proc/sys/kernel/random/uuid || exit 1
    profiles=$(nmcli -t -f UUID connection show) || exit 1
    if grep -Fxq "$uuid" <<< "$profiles"; then
        echo "Test UUID already exists" >&2
        exit 1
    fi

    outcome=$("$tool" start "$network" "$mode" "$uuid" < "$file" 2>/dev/null |
        sed -n 's/^outcome: //p')
    profiles=$(nmcli -t -f UUID connection show) || exit 1
    if grep -Fxq "$uuid" <<< "$profiles"; then
        profile=inactive
        active=$(nmcli -t -f UUID connection show --active) || exit 1
        if grep -Fxq "$uuid" <<< "$active"; then
            profile=active
        fi

        nmcli connection delete uuid "$uuid" > /dev/null || exit 1
    fi

    local wanted=gone
    if [[ $expected == success ]]; then
        wanted=active
    fi

    if [[ $outcome != "$expected" || $profile != "$wanted" ]]; then
        verdict=FAIL
        failures=$((failures + 1))
    fi

    printf '%-36s %-22s %-22s %7s %s %s\n' "$name" "$expected" "${outcome:-none}" \
        "$((SECONDS - began))" "$profile" "$verdict"
}

run "Correct passphrase" success "$ssid" "$passphrase_file"
run "Wrong passphrase" AuthenticationFailed "$ssid" "$wrong_passphrase_file"
run "Missing network" NetworkNotFound "$missing_ssid" "$wrong_passphrase_file"

if ((failures > 0)); then
    echo "$failures scenario(s) failed"
    exit 1
fi

echo "All scenarios passed"
