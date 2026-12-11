set -u
export LC_NUMERIC=C

: "${HS_NCS_ENV:?Set HS_NCS_ENV to the bash script that loads the NCS v3.2.4 environment}"
. "$HS_NCS_ENV" || exit 1

work="${HS_BT_WORK:-C:/ncs/tmp/bt}"
build="$work/b"
hex="$build/merged.hex"
serial="${HS_DK_SERIAL:-1050221418}"
[ -f "$hex" ] || { echo "No $hex. Run build_time_host.sh first." >&2; exit 1; }

time_run() {
    local name=$1 rc TIMEFORMAT=%3R
    shift
    { time "$@"; } 2> "$work/$name.time"
    rc=$?
    printf '%s,%.1f,%s\n' "$name" "$(cat "$work/$name.time")" "$rc"
}

west_flash() {
    west flash -d "$build" --dev-id "$serial" > "$work/wflash$1.log" 2>&1
}

nrfjprog_flash() {
    nrfjprog -f NRF52 --snr "$serial" --program "$hex" --sectorerase --verify > "$work/nflash$1.log" 2>&1 &&
        nrfjprog -f NRF52 --snr "$serial" --pinreset >> "$work/nflash$1.log" 2>&1
}

echo "hex bytes: $(($(wc -c < "$hex")))"
for i in 1 2 3; do time_run "west_flash$i" west_flash "$i"; done
for i in 1 2 3; do time_run "nrfjprog$i" nrfjprog_flash "$i"; done
grep -Ei 'runner|Flashing|nrfutil|jlink' "$work/wflash1.log" | head -4
