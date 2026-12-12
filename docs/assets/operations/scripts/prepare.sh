set -eu
repo="$(cd "$(dirname "$0")/../../../.." && pwd)"
patches="$repo/docs/assets/operations/patches"
work="${1:?usage: prepare.sh <short work folder, for example C:/ncs/tmp/ob>}"
mkdir -p "$work"
export_tree() {
    mkdir -p "$work/$2"
    git -C "$repo" archive "$1" firmware | tar -x -C "$work/$2"
}
bench_tree() {
    export_tree HEAD "$1"
    git -C "$work/$1" init -q
    git -C "$work/$1" config core.autocrlf false
    git -C "$work/$1" add -A
    git -C "$work/$1" -c user.name=bench -c user.email=bench@localhost commit -qm base
    for p in $2; do
        git -C "$work/$1" -c user.name=bench -c user.email=bench@localhost am -q "$patches"/000"$p"-*.patch
    done
}
bench_tree head "1 2 3"
printf 'CONFIG_SETTINGS_SHELL=y\n' > "$work/head/firmware/settings_shell.conf"
for v in 4:pipeline_inline 5:motion_after 6:no_mirror 7:sent_key 8:store_queue; do
    bench_tree "${v#*:}" "1 2"
    git -C "$work/${v#*:}" apply "$patches"/000"${v%%:*}"-*.patch
done
export_tree HEAD fp/clean
printf 'CONFIG_SETTINGS_NVS_NAME_CACHE=n\n' > "$work/fp/clean/firmware/fp_cache_off.conf"
printf 'CONFIG_LOG_MODE_IMMEDIATE=y\n' > "$work/fp/clean/firmware/fp_log_imm.conf"
printf 'CONFIG_USE_SEGGER_RTT=y\nCONFIG_SHELL_LOG_BACKEND=n\nCONFIG_LOG_BACKEND_UART=n\nCONFIG_LOG_BACKEND_RTT=y\n' > "$work/fp/clean/firmware/fp_log_rtt.conf"
for v in 4:pipeline_inline 5:motion_after 6:no_mirror 7:sent_key 8:store_queue; do
    export_tree HEAD "fp/${v#*:}"
    (cd "$work/fp/${v#*:}" && git apply "$patches"/000"${v%%:*}"-*.patch)
done
printf 'CONFIG_SETTINGS_NVS_NAME_CACHE_SIZE=256\n' > "$work/fp/sent_key/firmware/fp_cache256.conf"
export_tree e986465^ fp/cache_pre
export_tree e986465 fp/cache_post
export_tree b297be2^ fp/sensor_pre
export_tree b297be2 fp/sensor_post
echo "prepared $work"
