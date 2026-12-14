set -euo pipefail

: "${HS_SRC:?set HS_SRC to the repository checkout}"
: "${HS_NCS:?set HS_NCS to the west workspace}"
: "${HS_OUT:?set HS_OUT to the output folder}"

PLATFORM=native_sim/native/64
BOARD=nrf52840dk/nrf52840
TESTS="$HS_SRC/firmware/tests"
NCS_VERSION=$(sed -n 's/^  NCS_VERSION: *//p' "$HS_SRC/.github/workflows/build.yml")
SDK_VERSION=$(sed -n 's/^  SDK_VERSION: *//p' "$HS_SRC/.github/workflows/build.yml")
[[ $NCS_VERSION =~ ^v[0-9]+\.[0-9]+\.[0-9]+ ]] || { echo "no NCS_VERSION in build.yml" >&2; exit 2; }
[[ $SDK_VERSION =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "no SDK_VERSION in build.yml" >&2; exit 2; }
SDK_DIR="$HS_NCS/zephyr-sdk-$SDK_VERSION"

export ZEPHYR_TOOLCHAIN_VARIANT=${ZEPHYR_TOOLCHAIN_VARIANT:-host}
if [ -d "$SDK_DIR" ]; then
    export ZEPHYR_SDK_INSTALL_DIR="$SDK_DIR"
fi

usage() {
    echo "usage: linux.sh setup|twister|sanitize|coverage [twister arguments]" >&2
    echo "       linux.sh build [west build arguments]" >&2
    echo "       linux.sh fuzz packet|log|report [seconds]" >&2
    echo "       linux.sh tidy [app build folder in HS_OUT]" >&2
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
    uv export --project "$HS_SRC" --frozen --only-group linux --no-emit-project --quiet \
        | pip install --no-cache-dir -r /dev/stdin
    if [ ! -d "$HS_NCS/.west" ]; then
        west init -m https://github.com/nrfconnect/sdk-nrf --mr "$NCS_VERSION" "$HS_NCS"
    fi
    cd "$HS_NCS"
    if [ "$(git -C nrf describe --tags --exact-match 2>/dev/null)" != "$NCS_VERSION" ]; then
        if ! git -C nrf diff --quiet HEAD; then
            echo "$HS_NCS/nrf has local changes; cannot switch it to $NCS_VERSION" >&2
            exit 1
        fi
        git -C nrf fetch origin "+refs/tags/$NCS_VERSION:refs/tags/$NCS_VERSION"
        git -C nrf checkout --detach "$NCS_VERSION"
    fi
    west update --narrow -o=--depth=1
    pip install --no-cache-dir \
        -r zephyr/scripts/requirements.txt \
        -r nrf/scripts/requirements.txt \
        -r bootloader/mcuboot/scripts/requirements.txt
    west zephyr-export
    if [ ! -d "$SDK_DIR/arm-zephyr-eabi" ]; then
        rm -rf "$SDK_DIR"
        west sdk install --version "$SDK_VERSION" -H -t arm-zephyr-eabi -d "$SDK_DIR"
    fi
}

build() {
    local build="$HS_OUT/build-app"
    local export_dir="${HS_EXPORT:+$HS_EXPORT/app}"
    if [ -n "$export_dir" ]; then
        mkdir -p "$export_dir"
        rm -f "$export_dir/merged.hex" "$export_dir/zephyr.elf" "$export_dir/zephyr.map" "$export_dir/.config" "$export_dir/kconfig_symbols.txt"
    fi
    activate
    cd "$HS_NCS"
    ZEPHYR_TOOLCHAIN_VARIANT=zephyr west build -b "$BOARD" "$HS_SRC/firmware" -d "$build" "$@"
    if [ -n "$export_dir" ]; then
        cp "$build/merged.hex" "$build/firmware/zephyr/zephyr.elf" "$build/firmware/zephyr/zephyr.map" "$build/firmware/zephyr/.config" "$export_dir/"
        python3 "$HS_SRC/firmware/tools/kconfig_refs.py" "$build" --write-symbols "$export_dir/kconfig_symbols.txt"
    fi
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

tidy() {
    local build="$HS_OUT/${1:-build-tidy}"
    activate
    cd "$HS_NCS"
    if [ -z "${1:-}" ]; then
        ZEPHYR_TOOLCHAIN_VARIANT=zephyr west build -p always -b "$BOARD" "$HS_SRC/firmware" -d "$build"
    fi
    rm -rf "$build/codechecker"
    CodeChecker analyze "$build/firmware/compile_commands.json" --analyzers clang-tidy \
        --analyzer-config clang-tidy:take-config-from-directory=true \
        --review-status-config "$HS_SRC/ci/codechecker_review.yaml" \
        --file "$HS_SRC/firmware/src/*" --output "$build/codechecker"
    CodeChecker parse "$build/codechecker" --trim-path-prefix "$HS_SRC/"
}

task=${1:-}
[ $# -gt 0 ] && shift
case "$task" in
    setup) setup ;;
    build) build "$@" ;;
    twister) twister twister-out "$@" ;;
    sanitize) twister twister-san --enable-asan --enable-lsan --enable-ubsan "$@" ;;
    coverage) coverage "$@" ;;
    fuzz) fuzz "$@" ;;
    tidy) tidy "$@" ;;
    *) usage ;;
esac
