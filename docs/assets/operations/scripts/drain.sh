set -eu
hex="$1"
name="$2"
records="${3:-64}"
here="$(cd "$(dirname "$0")/.." && pwd)"
repo="$(cd "$here/../../.." && pwd)"
host="uv run --quiet --no-project --with pyserial python $here/scripts/obench_host.py"
out="$here/data/o4"
mkdir -p "$out"
cd "$here"
bash scripts/flash.sh "$hex"
$host meas --count "$records" --interval 300 --sweep 100 --out "$out/${name}_backlog"
$host shell "hs store stat" "kernel thread list" --out "$out/${name}_before_drain" --wait 2 | grep "count="
$host shell "hs store stat" --out "$out/${name}_drain" --wait 100 > /dev/null &
cap=$!
sleep 3
(cd "$repo/firmware/tools" && timeout 90 uv run ble_decode.py --count "$records") > "$out/${name}_drain.decoder.txt" 2>&1 || true
wait $cap
$host shell "kernel thread list" --out "$out/${name}_after_drain" --wait 2 > /dev/null
tail -1 "$out/${name}_drain.decoder.txt"
grep -c "messages dropped" "$out/${name}_drain.raw.log" || true
