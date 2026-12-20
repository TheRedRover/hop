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

wrong_passphrase_file=$(mktemp)
trap 'rm -f "$wrong_passphrase_file"' EXIT
echo "hop-wrong-passphrase-$RANDOM" > "$wrong_passphrase_file"

failures=0
printf '%-36s %-22s %-22s %7s %s\n' Scenario Expected Outcome Seconds Profile

new_uuid() {
    cat /proc/sys/kernel/random/uuid
}

profile_exists() {
    nmcli -t -f UUID connection show | grep -qx "$1"
}

# start ARGS... : the outcome of one start request.
start() {
    local ssid=$1 file=$2 uuid=$3
    "$tool" start "$ssid" "$mode" "$uuid" < "$file" 2>/dev/null | sed -n 's/^outcome: //p'
}

# start_and_crash SSID FILE UUID: start a request and kill it a second later, as a crash would.
start_and_crash() {
    local ssid=$1 file=$2 uuid=$3
    "$tool" start "$ssid" "$mode" "$uuid" < "$file" > /dev/null 2>&1 &
    local pid=$!
    sleep 1
    kill -9 "$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
}

find_outcome() {
    "$tool" find "$1" 2>/dev/null | sed -n 's/^outcome: //p'
}

# report NAME EXPECTED OUTCOME SECONDS UUID KEEP: print one row; KEEP says whether the profile
# should stay. A kept profile is deleted afterwards so that every scenario starts clean.
report() {
    local name=$1 expected=$2 outcome=$3 seconds=$4 uuid=$5 keep=$6 profile=gone
    profile_exists "$uuid" && profile=kept

    local wanted=gone verdict=PASS
    [[ $keep == yes ]] && wanted=kept
    if [[ $outcome != "$expected" || $profile != "$wanted" ]]; then
        verdict=FAIL
        failures=$((failures + 1))
    fi

    printf '%-36s %-22s %-22s %7s %s %s\n' "$name" "$expected" "${outcome:-none}" "$seconds" \
        "$profile" "$verdict"
}

forget() {
    profile_exists "$1" && nmcli connection delete uuid "$1" > /dev/null
}

run() {
    local name=$1 expected=$2 keep=$3 uuid=$4
    shift 4
    local began=$SECONDS outcome
    outcome=$("$@")
    report "$name" "$expected" "$outcome" $((SECONDS - began)) "$uuid" "$keep"
}

uuid=$(new_uuid)
run "Correct passphrase" success yes "$uuid" start "$ssid" "$passphrase_file" "$uuid"
forget "$uuid"

uuid=$(new_uuid)
start_and_crash "$ssid" "$passphrase_file" "$uuid"
run "Crash while connecting" success yes "$uuid" find_outcome "$uuid"
run "Crash after connecting" success yes "$uuid" find_outcome "$uuid"
forget "$uuid"

uuid=$(new_uuid)
run "Profile gone after reboot" Interrupted no "$uuid" find_outcome "$uuid"

uuid=$(new_uuid)
run "Wrong passphrase" AuthenticationFailed no "$uuid" start "$ssid" "$wrong_passphrase_file" "$uuid"

uuid=$(new_uuid)
start_and_crash "$ssid" "$wrong_passphrase_file" "$uuid"
run "Crash with wrong passphrase" AuthenticationFailed no "$uuid" find_outcome "$uuid"

uuid=$(new_uuid)
run "Missing network" NetworkNotFound no "$uuid" start "$missing_ssid" "$wrong_passphrase_file" "$uuid"

if ((failures > 0)); then
    echo "$failures scenario(s) failed"
    exit 1
fi

echo "All scenarios passed"
