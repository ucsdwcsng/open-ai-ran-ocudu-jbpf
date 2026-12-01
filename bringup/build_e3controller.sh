#!/usr/bin/env bash
# Build the E3Controller (sibling checkout ../E3Controller) against this tree's jbpf, in the builder container.
# libe3 is installed inside the E3Controller tree (out/libe3), not in /usr/local, so no sudo is involved.
# The container has network access: libe3's configure step fetches tl::expected from GitHub (FetchContent).
# Do not run this while the gNB is building: jbpf builds part of itself inside its source tree.
#
#   bringup/build_e3controller.sh        -> ../E3Controller/out/bin/e3_controller
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
E3C="$(cd "$REPO/../E3Controller" 2>/dev/null && pwd)" ||
  { echo "ERROR: no ../E3Controller: git clone --recurse-submodules https://github.com/wineslab/E3Controller.git"; exit 1; }
docker image inspect e3-edgeric-builder >/dev/null 2>&1 ||
  docker build -t e3-edgeric-builder -f "$REPO/bringup/docker/builder.Dockerfile" "$REPO/bringup/docker"
exec docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp \
  -e OCUDU_DIR="$REPO" -e LIBE3_PREFIX="$E3C/out/libe3" \
  -v "$REPO:$REPO" -v "$E3C:$E3C" -w "$E3C" e3-edgeric-builder ./build.sh "$@"
