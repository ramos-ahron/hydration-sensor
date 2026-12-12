set -eu

here="$(cd "$(dirname "$0")" && pwd)"
exec uv run --quiet --no-project --with pyserial python "$here/crash_time.py" "$@"
