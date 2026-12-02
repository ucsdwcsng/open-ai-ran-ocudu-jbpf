#!/usr/bin/env bash
# Start or stop the E3 stack of this bench: E3Controller (jbpf IPC primary) first, then the 26.10 gNB on the
# X410 with no core. Logs and pid files go to bringup/run/.
#
#   bringup/run_e3_stack.sh start     # controller, then the gNB (about 40 s until "gNB started")
#   bringup/run_e3_stack.sh stop
#   bringup/run_e3_stack.sh status
#
# The gNB transmits on n41 (2515.02 MHz) while it runs.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
E3C="$(cd "$REPO/../E3Controller" && pwd)"
RUN="$REPO/bringup/run"
mkdir -p "$RUN"

alive() { [[ -f "$RUN/$1.pid" ]] && kill -0 "$(cat "$RUN/$1.pid")" 2>/dev/null; }

stop_one() {
  if alive "$1"; then
    kill -INT "$(cat "$RUN/$1.pid")"
    for _ in $(seq 1 120); do alive "$1" || break; sleep 0.25; done
    alive "$1" && kill -KILL "$(cat "$RUN/$1.pid")"
  fi
  rm -f "$RUN/$1.pid"
}

case "${1:-}" in
  start)
    alive e3c || { nohup "$E3C/out/bin/e3_controller" --config "$REPO/bringup/e3/e3_controller.yml" \
                     >"$RUN/e3c.log" 2>&1 & echo $! >"$RUN/e3c.pid"; sleep 2; }
    alive e3c || { echo "E3Controller did not start: $RUN/e3c.log"; exit 1; }
    if ! alive gnb; then
      # exec, so that the pid recorded is the gNB's and not a wrapper shell's.
      (cd "$REPO/bringup/ota" && exec nohup "$REPO/build/apps/gnb/gnb" -c gnb_ota_tdd_n41_20mhz.yml \
         -c ru_x410.yml -c jbpf_e3.yml -c no_core.yml >"$RUN/gnb.out" 2>&1) &
      echo $! >"$RUN/gnb.pid"
      for _ in $(seq 1 120); do
        grep -q "gNB started" "$RUN/gnb.out" 2>/dev/null && break
        alive gnb || { echo "the gNB exited: $RUN/gnb.out"; exit 1; }
        sleep 0.5
      done
    fi
    grep -q "gNB started" "$RUN/gnb.out" && echo "E3Controller and gNB are up" || { echo "gNB not up yet"; exit 1; }
    ;;
  stop)
    stop_one gnb
    stop_one e3c
    echo "stopped"
    ;;
  status)
    for p in e3c gnb; do alive "$p" && echo "$p: running (pid $(cat "$RUN/$p.pid"))" || echo "$p: not running"; done
    ;;
  *)
    echo "usage: $0 start|stop|status"; exit 2 ;;
esac
