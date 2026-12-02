#!/usr/bin/env bash
# Start or stop the E3 stack of this bench: the Open5GS core (docker compose, bringup/core), E3Controller (jbpf
# IPC primary), then the 26.10 gNB on the X410. Logs and pid files go to bringup/run/.
#
#   bringup/run_e3_stack.sh start            # core, controller, gNB (about 40 s until "gNB started")
#   bringup/run_e3_stack.sh start --no-core  # controller and gNB only: the cell is up, no UE can register
#   bringup/run_e3_stack.sh stop             # gNB, controller, core
#   bringup/run_e3_stack.sh status
#
# Subscribers: SIMS (default ~/.config/edgeric-ota/sims-314370.conf), one "IMSI K OPc [static IP]" per line. The
# file holds keys and stays outside the repository; start converts it to bringup/run/core/subscribers.csv, which
# the core loads. Without the file the core starts with one test subscriber.
#
# Cores: this machine has ten fast cores (5-9, 15-19) and ten slow ones. The gNB's threads run at real-time
# priority (the binary needs cap_sys_nice, see README.md): on a slow core they cannot keep up with the radio (it
# reports late transmissions every second), and they preempt anything sharing a core. So the gNB is kept on
# GNB_CORES (default 5-9,15-16, fast cores only) and three fast cores are left free: 18 and 19 for the
# controller (threads: in e3/e3_controller.yml), 17 for a dApp (taskset -c 17).
#
# The gNB transmits on n41 (2515.02 MHz) while it runs.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
E3C="$(cd "$REPO/../E3Controller" && pwd)"
RUN="$REPO/bringup/run"
SIMS="${SIMS:-$HOME/.config/edgeric-ota/sims-314370.conf}"
GNB_CORES="${GNB_CORES:-5-9,15-16}"
COMPOSE=(docker compose -f "$REPO/bringup/core/docker-compose.yml")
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

core_up() { [[ "$(docker inspect -f '{{.State.Health.Status}}' open5gs_5gc 2>/dev/null)" == healthy ]]; }

start_core() {
  core_up && return 0
  mkdir -p "$RUN/core"
  # Name,IMSI,Key,OP_Type,OP/OPc,AMF,QCI,IP_alloc (bringup/core/open5gs/add_users.py).
  if [[ -r "$SIMS" ]]; then
    awk '!/^[[:space:]]*(#|$)/ { printf "ue%d,%s,%s,opc,%s,8000,9,%s\n", ++n, $1, $2, $3, $4 }' "$SIMS" \
      >"$RUN/core/subscribers.csv"
  else
    echo "  no $SIMS: the core gets one test subscriber"
    echo "ue1,314370000000001,00112233445566778899aabbccddeeff,opc,63bfa50ee6523365ff14c1f45f88737d,8000,9," \
      >"$RUN/core/subscribers.csv"
  fi
  chmod 600 "$RUN/core/subscribers.csv"
  SUBSCRIBER_DIR="$RUN/core" "${COMPOSE[@]}" up -d 5gc >"$RUN/core.log" 2>&1 ||
    { echo "the core did not start: $RUN/core.log"; exit 1; }
  for _ in $(seq 1 90); do core_up && break; sleep 1; done
  core_up || { echo "the core is not healthy: docker logs open5gs_5gc"; exit 1; }
}

case "${1:-}" in
  start)
    CORE_CFG=core_docker.yml
    if [[ "${2:-}" == --no-core ]]; then CORE_CFG=no_core.yml; else start_core; fi
    # The controller's configuration takes absolute paths: fill in this checkout's.
    sed -e "s|@REPO@|$REPO|g" -e "s|@E3C@|$E3C|g" "$REPO/bringup/e3/e3_controller.yml" >"$RUN/e3_controller.yml"
    alive e3c || { nohup "$E3C/out/bin/e3_controller" --config "$RUN/e3_controller.yml" \
                     >"$RUN/e3c.log" 2>&1 & echo $! >"$RUN/e3c.pid"; sleep 2; }
    alive e3c || { echo "E3Controller did not start: $RUN/e3c.log"; exit 1; }
    if ! alive gnb; then
      # exec, so that the pid recorded is the gNB's and not a wrapper shell's.
      (cd "$REPO/bringup/ota" && exec nohup taskset -c "$GNB_CORES" "$REPO/build/apps/gnb/gnb" -c gnb_ota_tdd_n41_20mhz.yml \
         -c ru_x410.yml -c jbpf_e3.yml -c "$CORE_CFG" >"$RUN/gnb.out" 2>&1) &
      echo $! >"$RUN/gnb.pid"
      for _ in $(seq 1 120); do
        grep -q "gNB started" "$RUN/gnb.out" 2>/dev/null && break
        alive gnb || { echo "the gNB exited: $RUN/gnb.out"; exit 1; }
        sleep 0.5
      done
    fi
    grep -q "gNB started" "$RUN/gnb.out" || { echo "gNB not up yet"; exit 1; }
    if [[ "$CORE_CFG" == no_core.yml ]]; then
      echo "E3Controller and gNB are up (no core)"
    else
      grep -q "Connection to AMF on" "$RUN/gnb.out" && echo "core, E3Controller and gNB are up; the gNB is connected to the AMF" ||
        { echo "the gNB is up but not connected to the AMF: $RUN/gnb.out"; exit 1; }
    fi
    ;;
  stop)
    stop_one gnb
    stop_one e3c
    "${COMPOSE[@]}" down >>"$RUN/core.log" 2>&1 || true
    echo "stopped"
    ;;
  status)
    core_up && echo "core: running" || echo "core: not running"
    for p in e3c gnb; do alive "$p" && echo "$p: running (pid $(cat "$RUN/$p.pid"))" || echo "$p: not running"; done
    ;;
  *)
    echo "usage: $0 start [--no-core] | stop | status"; exit 2 ;;
esac
