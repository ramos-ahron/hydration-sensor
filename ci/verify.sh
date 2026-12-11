set -euo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && { pwd -W 2>/dev/null || pwd; })
export PYTHONPATH="$REPO"
HS_BASH=$(cygpath -w "$BASH" 2>/dev/null || echo "$BASH")
export HS_BASH
exec uv run --project "$REPO" --package hydration-sensor-ci python -m ci.tools.verify "$@"
