set -u
. /ncs/.venv/bin/activate
export ZEPHYR_TOOLCHAIN_VARIANT=zephyr
W=/out/bt
rm -rf "$W" && mkdir -p "$W" && cp -r /src/firmware "$W/firmware" && rm -rf "$W/firmware/build"
cd /ncs || exit 1
tb() {
    local name=$1 src=$2 out=$3
    shift 3
    local s e rc
    s=$(date +%s%N)
    west build -b nrf52840dk/nrf52840 "$src" -d "$out" "$@" > "$W/$name.log" 2>&1
    rc=$?
    e=$(date +%s%N)
    printf '%s,%d.%d,%s\n' "$name" "$(((e - s) / 1000000000))" "$((((e - s) / 100000000) % 10))" "$rc"
}
export ZEPHYR_SDK_INSTALL_DIR=/ncs/zephyr-sdk
for i in 1 2 3; do CCACHE_DISABLE=1 tb "bind_nocache$i" /src/firmware "$W/b1" -p always; done
for i in 1 2 3; do CCACHE_DISABLE=1 tb "vol_nocache$i" "$W/firmware" "$W/b2" -p always; done
ccache -C > /dev/null
tb vol_ccache_fill "$W/firmware" "$W/b3" -p always
for i in 1 2; do tb "vol_ccache_warm$i" "$W/firmware" "$W/b3" -p always; done
tb vol_noop "$W/firmware" "$W/b3"
touch "$W/firmware/src/ui/led.c"
tb vol_one_file "$W/firmware" "$W/b3"
tb bind_noop /src/firmware "$W/b1"
if [ ! -d /ncs/zephyr-sdk-0.17.0/arm-zephyr-eabi ]; then
    west sdk install --version 0.17.0 -H -t arm-zephyr-eabi -d /ncs/zephyr-sdk-0.17.0 > "$W/sdk017.log" 2>&1
fi
export ZEPHYR_SDK_INSTALL_DIR=/ncs/zephyr-sdk-0.17.0
for i in 1 2 3; do CCACHE_DISABLE=1 tb "sdk017_vol$i" "$W/firmware" "$W/b017" -p always; done
touch "$W/firmware/src/ui/led.c"
tb sdk017_one_file "$W/firmware" "$W/b017"
sha256sum "$W/b017/firmware/zephyr/zephyr.bin"
