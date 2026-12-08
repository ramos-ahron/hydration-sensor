set -u
work="${1:?usage: build_all.sh <work folder from prepare.sh>}"
here="$(cd "$(dirname "$0")" && pwd)"
build() {
    powershell -NoProfile -ExecutionPolicy Bypass -File "$here/build.ps1" -Src "$work/$1/firmware" -Out "$work/$2" -Conf "$3" > "$work/$2.summary" 2>&1
}
bench() {
    build "$1" "b_$2" "$3"
    echo "b_$2 exit=$?"
}
size() {
    build "fp/$1" "f_$2" "$3"
    echo "$2,$?,$(grep 'FLASH:' "$work/f_$2.summary" | awk '{print $2}'),$(grep ' RAM:' "$work/f_$2.summary" | awk '{print $2}')"
}
bench head head "bench.conf"
bench head cache_off "bench.conf;cache_off.conf"
bench head log_imm "bench.conf;log_immediate.conf"
bench head log_rtt "bench.conf;log_rtt.conf"
bench head log_buf4k "bench.conf;log_buf4k.conf"
bench head settings_shell "bench.conf;settings_shell.conf"
bench pipeline_inline pipeline_inline "bench.conf"
bench motion_after motion_after "bench.conf"
bench no_mirror no_mirror "bench.conf"
bench sent_key sent_key "bench.conf;cache_256.conf"
bench store_queue store_queue "bench.conf"
{
    echo "image,exit,flash_bytes,ram_bytes"
    size clean head ""
    size clean cache_off "fp_cache_off.conf"
    size clean log_immediate "fp_log_imm.conf"
    size clean log_rtt "fp_log_rtt.conf"
    size pipeline_inline pipeline_inline ""
    size motion_after motion_after ""
    size no_mirror no_mirror ""
    size sent_key sent_key "fp_cache256.conf"
    size store_queue store_queue ""
    size cache_pre commit_e986465_parent ""
    size cache_post commit_e986465 ""
    size sensor_pre commit_b297be2_parent ""
    size sensor_post commit_b297be2 ""
} > "$work/footprint.csv"
cat "$work/footprint.csv"
