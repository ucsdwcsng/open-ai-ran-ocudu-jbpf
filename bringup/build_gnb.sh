#!/usr/bin/env bash
# Build the jbpf gNB with the UHD driver for this bench's X410.
#
#   bringup/build_gnb.sh            in the builder container (bringup/docker/builder.Dockerfile)
#   bringup/build_gnb.sh --host     on the host, once its -dev packages are installed (see bringup/README.md)
#   bringup/build_gnb.sh [--host] --tests     also build and run the EdgeRIC scheduler unit tests
#
# Both modes use the same build directory, <repo>/build, and the host's UHD in /usr/local: the container mounts
# the repository at its host path and /usr/local read-only. Run the jbpf submodule init and
# ./apply_jbpf_patches.sh first (README_JBPF.md, section 2).
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
MODE=docker; TESTS=OFF
for a in "$@"; do
  case "$a" in
    --host) MODE=host ;;
    --inside) MODE=inside ;;
    --tests) TESTS=ON ;;
    *) echo "unknown option $a"; exit 1 ;;
  esac
done

if [ "$MODE" = docker ]; then
  docker image inspect e3-edgeric-builder >/dev/null 2>&1 ||
    docker build -t e3-edgeric-builder -f "$REPO/bringup/docker/builder.Dockerfile" "$REPO/bringup/docker"
  PARENT="$(dirname "$REPO")"
  E3C=(); [ -d "$PARENT/E3Controller" ] && E3C=(-v "$PARENT/E3Controller:$PARENT/E3Controller:ro")
  exec docker run --rm --network none -u "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$REPO:$REPO" -v /usr/local:/usr/local:ro ${E3C[@]+"${E3C[@]}"} -w "$REPO" \
    e3-edgeric-builder bringup/build_gnb.sh --inside $([ "$TESTS" = ON ] && echo --tests)
fi

mkdir -p "$REPO/build" && cd "$REPO/build"
CC=clang CXX=clang++ cmake -GNinja -DCMAKE_BUILD_TYPE=Release \
  -DENABLE_JBPF=ON -DENABLE_UHD=ON -DENABLE_ZEROMQ=ON -DENABLE_DPDK=OFF \
  -DBUILD_TESTING="$TESTS" -DCMAKE_PREFIX_PATH=/usr/local ..
# jbpf stages its headers into out/inc while it builds its libraries, and each library reads the headers of the one
# before it: build them one after the other, or the build races (jbpf_mem_mgmt.h not found).
ninja jbpf_mem_mgmt
ninja jbpf_io
ninja jbpf
ninja gnb
ldd apps/gnb/gnb | grep libuhd
if [ "$TESTS" = ON ]; then
  ninja scheduler_policy_test
  tests/unittests/scheduler/policy/scheduler_policy_test --gtest_filter='*edgeric*:*mailbox*' --gtest_brief=1
fi
