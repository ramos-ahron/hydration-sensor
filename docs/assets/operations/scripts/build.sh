set -u

src="${1:?usage: build.sh <firmware folder> <build folder> [extra conf files]}"
out="${2:?usage: build.sh <firmware folder> <build folder> [extra conf files]}"
conf="${3:-}"
: "${HS_NCS_ENV:?Set HS_NCS_ENV to the bash script that loads the NCS v3.2.4 environment}"

. "$HS_NCS_ENV" || exit 1

cmake_args=()
if [ -n "$conf" ]; then
    cmake_args=(-- "-DEXTRA_CONF_FILE=$conf")
fi

west build -p always -b nrf52840dk/nrf52840 "$src" -d "$out" "${cmake_args[@]}" 2>&1 |
    tee "$out.log" |
    grep -Ei 'error|warning|FLASH:|RAM:|Memory region'
exit "${PIPESTATUS[0]}"
