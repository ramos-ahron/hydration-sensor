set -u

repo="${1:?usage: build_time_host.sh <repo folder>}"
: "${HS_NCS_ENV:?Set HS_NCS_ENV to the bash script that loads the NCS v3.2.4 environment}"
[ -d "$repo/firmware" ] || { echo "No firmware folder in $repo" >&2; exit 1; }

work=C:/ncs/tmp/bt
out="$work/b"
rm -rf "$work" && mkdir -p "$work" && cp -r "$repo/firmware" "$work/firmware" && rm -rf "$work/firmware/build"
. "$HS_NCS_ENV" || exit 1

time_build() {
    local name=$1 s e rc
    shift
    s=$(date +%s%N)
    west build -b nrf52840dk/nrf52840 "$work/firmware" -d "$out" "$@" > "$work/$name.log" 2>&1
    rc=$?
    e=$(date +%s%N)
    printf '%s,%d.%d,%s\n' "$name" "$(((e - s) / 1000000000))" "$((((e - s) / 100000000) % 10))" "$rc"
}

for i in 1 2 3; do time_build "clean$i" -p always; done
time_build noop
touch "$work/firmware/src/ui/led.c"
time_build one_file
time_build noop2

printf 'ccache: %s\n' "$(grep -E 'CCACHE|ccache' "$out/firmware/CMakeCache.txt" | head -2 | awk 'NR > 1 { printf " | " } { printf "%s", $0 }')"
grep -E '^[[:space:]]+(FLASH|RAM):' "$work/clean3.log"
