set -euo pipefail

: "${HS_SRC:?set HS_SRC to the repository checkout}"
: "${HS_NCS:?set HS_NCS to the west workspace}"
: "${HS_OUT:?set HS_OUT to the output folder}"

PLATFORM=native_sim/native/64
TESTS="$HS_SRC/firmware/tests"
NCS_VERSION=$(sed -n 's/^  NCS_VERSION: *//p' "$HS_SRC/.github/workflows/build.yml")

export ZEPHYR_TOOLCHAIN_VARIANT=${ZEPHYR_TOOLCHAIN_VARIANT:-host}

usage() {
    echo "usage: linux.sh setup|twister|sanitize|coverage [twister arguments]" >&2
    echo "       linux.sh fuzz packet|log [seconds]" >&2
    exit 2
}

activate() {
    if [ -f "$HS_NCS/.venv/bin/activate" ]; then
        . "$HS_NCS/.venv/bin/activate"
    fi
}

setup() {
    if [ ! -f "$HS_NCS/.venv/bin/activate" ]; then
        python3 -m venv "$HS_NCS/.venv"
    fi
    activate
    pip install --no-cache-dir west gcovr
    if [ ! -d "$HS_NCS/.west" ]; then
        west init -m https://github.com/nrfconnect/sdk-nrf --mr "$NCS_VERSION" "$HS_NCS"
    fi
    cd "$HS_NCS"
    west update --narrow -o=--depth=1
    pip install --no-cache-dir \
        -r zephyr/scripts/requirements.txt \
        -r nrf/scripts/requirements.txt \
        -r bootloader/mcuboot/scripts/requirements.txt
    west zephyr-export
}

twister() {
    local out=$1
    shift
    activate
    cd "$HS_NCS"
    west twister -T "$TESTS" -p "$PLATFORM" --inline-logs -O "$HS_OUT/$out" "$@"
}

coverage() {
    twister twister-cov --enable-coverage --coverage --coverage-tool gcovr \
        --coverage-formats html,txt --coverage-basedir "$HS_SRC/firmware" "$@"
    if [ -n "${HS_EXPORT:-}" ]; then
        rm -rf "$HS_EXPORT/coverage"
        cp -r "$HS_OUT/twister-cov/coverage" "$HS_EXPORT/coverage"
    fi
}

fuzz() {
    local target=${1:?name a target in firmware/fuzz}
    local seconds=${2:-60}
    local build="$HS_OUT/fuzz-$target"
    local corpus="$HS_OUT/fuzz-corpus/$target"
    activate
    cd "$HS_NCS"
    ZEPHYR_TOOLCHAIN_VARIANT=llvm west build --no-sysbuild -p always -b "$PLATFORM" \
        "$HS_SRC/firmware/fuzz/$target" -d "$build"
    mkdir -p "$corpus"
    "$build/zephyr/zephyr.exe" -max_total_time="$seconds" \
        -artifact_prefix="$HS_OUT/fuzz-crash-$target-" "$corpus"
}

task=${1:-}
[ $# -gt 0 ] && shift
case "$task" in
    setup) setup ;;
    twister) twister twister-out "$@" ;;
    sanitize) twister twister-san --enable-asan --enable-lsan --enable-ubsan "$@" ;;
    coverage) coverage "$@" ;;
    fuzz) fuzz "$@" ;;
    *) usage ;;
esac
