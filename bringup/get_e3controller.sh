#!/usr/bin/env bash
# Get the E3Controller this tree needs: Northeastern's wineslab/E3Controller at the commit below, plus the slot
# service model (RAN function 3), which is kept here as patches (bringup/e3controller/) until it has a home
# upstream. The result is the sibling checkout ../E3Controller on branch edgeric-slot-sm, which
# bringup/build_e3controller.sh builds.
#
#   bringup/get_e3controller.sh          # clone, check out the base commit, apply the patches
#
# It does nothing to an existing ../E3Controller. To refresh the patches from that checkout after changing it:
#   git -C ../E3Controller format-patch $BASE..edgeric-slot-sm -o "$PWD/bringup/e3controller"
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
URL="${E3C_URL:-https://github.com/wineslab/E3Controller.git}"
BASE=2a2545b   # "Update libe3 to 0.4.0 and make its log level configurable (#21)"
DEST="$(dirname "$REPO")/E3Controller"

if [[ -e "$DEST" ]]; then
  echo "$DEST exists: left as it is (branch $(git -C "$DEST" rev-parse --abbrev-ref HEAD))"
  exit 0
fi
git clone "$URL" "$DEST"
git -C "$DEST" checkout -q -b edgeric-slot-sm "$BASE"
git -C "$DEST" submodule update --init --recursive
# The committer is whoever runs this; the author of each patch is kept.
git -C "$DEST" -c user.name="${GIT_AUTHOR_NAME:-e3controller patches}" -c user.email="${GIT_AUTHOR_EMAIL:-none@localhost}" \
  am "$REPO"/bringup/e3controller/*.patch
echo "E3Controller with the slot service model is in $DEST; build it with bringup/build_e3controller.sh"
