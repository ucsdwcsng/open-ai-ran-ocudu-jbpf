#!/bin/bash
# Build the jbpf-enabled OCUDU gNB image from this repo.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
docker build -t ocudu-gnb-jbpf:local -f "$HERE/docker/jbpf.Dockerfile" "$HERE"
echo "Built ocudu-gnb-jbpf:local  (import: k3d image import ocudu-gnb-jbpf:local -c <cluster>)"
