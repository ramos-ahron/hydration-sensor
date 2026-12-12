set -eu
hex="$1"
serial="${HS_DK_SERIAL:-1050221418}"
nrfjprog --program "$hex" --sectorerase --verify -r -s "$serial" > /dev/null 2>&1 || nrfjprog --program "$hex" --sectorerase --verify -r -s "$serial"
nrfjprog --pinreset -s "$serial" > /dev/null 2>&1 || true
sleep 4
