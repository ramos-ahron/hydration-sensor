set -euo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && { pwd -W 2>/dev/null || pwd; })
export PYTHONPATH="$REPO"
exec uv run --quiet --project "$REPO" --package hydration-sensor-ci python -m ci.tools.commits "$@"
