set -euo pipefail

command -v docker >/dev/null || { echo "docker is not on PATH. Start Docker Desktop." >&2; exit 2; }

IMAGE=hs-ci
CI_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$CI_DIR/.." && pwd)

case "$(uname -s)" in
    MINGW* | MSYS* | CYGWIN*)
        export MSYS_NO_PATHCONV=1
        REPO=$(cd "$REPO" && pwd -W)
        EXPORT=${HS_EXPORT:-C:/ncs/tmp/lx}
        ;;
    *)
        EXPORT=${HS_EXPORT:-$HOME/.cache/hs/lx}
        ;;
esac

DOCKERFILE_HASH=$(sha256sum "$CI_DIR/Dockerfile" | cut -d' ' -f1)
IMAGE_HASH=$(docker image inspect --format '{{index .Config.Labels "hs.dockerfile"}}' "$IMAGE" 2>/dev/null || true)
if [ "$IMAGE_HASH" != "$DOCKERFILE_HASH" ]; then
    docker build --quiet --label "hs.dockerfile=$DOCKERFILE_HASH" -t "$IMAGE" "$REPO/ci" >/dev/null
fi

mkdir -p "$EXPORT"
exec docker run --rm -i -v "$REPO:/src:ro" -v hs-ncs:/ncs -v hs-out:/out -v "$EXPORT:/export" \
    -e HS_EXPORT=/export "$IMAGE" bash /src/ci/linux.sh "$@"
