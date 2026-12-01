#!/usr/bin/env bash
# Build and verify the EdgeRIC-RT codelets (rt_report, rt_ctrl v1, rt_ctrl_mbx v2) with the jbpf SDK image, as
# jrtc-apps/codelets/make.sh -d edgeric_rt does in the tutorial repository. Each object must print
# "Program terminates within N instructions"; "Failed verification" means the SDK's verifier rejected it.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SDK="${SDK_IMAGE:-ghcr.io/microsoft/jrtc-apps/srs-jbpf-sdk:latest}"
docker run --rm --network none -u "$(id -u):$(id -g)" -v "$HERE/edgeric/codelets:/codelet" \
  --entrypoint /usr/bin/make --env USE_JRTC=1 "$SDK" -C /codelet/edgeric_rt "$@"
