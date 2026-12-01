#!/usr/bin/env bash
# iperf3 traffic for over-the-air COTS UEs. Phones drop unsolicited inbound connections on the cellular
# interface, so the robust arrangement is servers on the UPF and clients ON the devices (ssh / Termux):
# the client's -R makes the UPF the downlink sender, and -C still picks the sender's congestion control.
#
#   bash scripts/traffic_ota.sh servers [N]          start N iperf3 servers on the UPF (ports 5201..5200+N,
#                                                    default one per registered UE) and print each device's
#                                                    ready-to-paste client line. Re-running is harmless.
#   bash scripts/traffic_ota.sh status               per-port rate over the last reported second
#   bash scripts/traffic_ota.sh stop                 stop every iperf3 on the UPF (servers and clients)
#
# On the device, against 10.45.0.1 (one port per concurrent flow):
#   iperf3 -c 10.45.0.1 -p 5201 -R -t 600 -C cubic      DL bulk    (-C bbr for demo 3's split)
#   iperf3 -c 10.45.0.1 -p 5201 -R -u -b 100M -t 600    DL UDP backlog (demo 2)
#   iperf3 -c 10.45.0.1 -p 5202 -R -b 2M -t 600         DL paced "video call" (demo 3, second session)
#   iperf3 -c 10.45.0.1 -p 5201 -t 60                   UL (no -R)
# If the device's iperf3 rejects -C: kubectl exec -n open5gs <UPF> -c open5gs-upf -- \
#   sysctl -w net.ipv4.tcp_congestion_control=bbr   (per-netns; the host is untouched)
#
# For UEs that DO accept inbound connections (a modem on a PC), `start` drives UPF-side clients against
# servers on the UE instead -- ports 5200/5400 + the UE IP's last octet:
#   bash scripts/traffic_ota.sh start [--ue N] [--cc ALGO] [--rate R] [--udp [R]] [--time T] [--video R]
set -u
HR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export PATH="$HOME/.local/bin:$PATH"
export KUBECONFIG="${KUBECONFIG:-$(k3d kubeconfig write "${K3D_CLUSTER:-edgeric-ocudu-jbpf-cluster}" 2>/dev/null)}"
usage() { awk 'NR > 1 && /^#/ {sub(/^# ?/, ""); print; next} NR > 1 {exit}' "$0"; exit "${1:-1}"; }

UPF=$(kubectl get pods -n open5gs --no-headers -o custom-columns=:.metadata.name 2>/dev/null | grep '^open5gs-upf-')
[ -n "$UPF" ] || { echo "ERROR: no UPF pod found (stale KUBECONFIG? export it as in step 0 of run_ota_cots.md)"; exit 1; }
upf()    { kubectl exec -n open5gs "$UPF" -c open5gs-upf -- bash -c "$1" 2>/dev/null; }
upf_bg() { setsid nohup kubectl exec -n open5gs "$UPF" -c open5gs-upf -- "$@" >/dev/null 2>&1 </dev/null & }

# UE IP -> number, from the core: "10.45.0.2=1,10.45.0.3=2". A UE only appears once it has a PDU session.
ue_map() { bash "$HR/scripts/core_ue_info.sh" --tcp-map 2>/dev/null | tail -1 | tr ',' '\n' | grep '='; }

[ $# -ge 1 ] || usage
CMD=$1; shift
ONLY=""; CC=cubic; RATE=""; UDP=""; T=86400; VIDEO=""; POSN=""
while [ $# -gt 0 ]; do
  case "$1" in
    [0-9]*)  POSN="$1"; shift ;;
    --ue)    ONLY="$2"; shift 2 ;;
    --cc)    CC="$2"; shift 2 ;;
    --rate)  RATE="$2"; shift 2 ;;
    --udp)   case "${2:-}" in ''|--*) UDP=100M; shift ;; *) UDP="$2"; shift 2 ;; esac ;;
    --time)  T="$2"; shift 2 ;;
    --video) VIDEO="$2"; shift 2 ;;
    -h|--help) usage 0 ;;
    *) echo "unknown option $1"; usage ;;
  esac
done

# "stop" without --ue kills every UPF-side client and needs no UE map, so it works after the UEs detach.
if [ "$CMD" = stop ] && [ -z "$ONLY" ]; then
  upf 'pkill -9 -x iperf3; true' </dev/null
  echo "stopped every iperf3 on the UPF (servers and clients); 'servers' brings the servers back"; exit 0
fi

MAP=$(ue_map)
[ -n "$MAP" ] || { echo "ERROR: no registered UEs with a PDU session (bash scripts/core_ue_info.sh)"; exit 1; }

sel() {  # "ip n" lines, honouring --ue
  echo "$MAP" | while IFS='=' read -r ip n; do
    [ -z "$ONLY" ] || [ "$n" = "$ONLY" ] || continue
    echo "$ip $n"
  done
}
[ -n "$(sel)" ] || { echo "ERROR: UE $ONLY is not registered. Known: $(echo "$MAP" | tr '\n' ' ')"; exit 1; }

case "$CMD" in
  servers)
    N=${POSN:-$(echo "$MAP" | grep -c '=')}
    # one port per UE, plus one spare so a second flow to the same UE (demo 3's video) has somewhere to go
    N=$((N + 1))
    upf 'for p in $(seq 5201 '"$((5200 + N))"'); do
           pgrep -f "[i]perf3 -s -p $p" >/dev/null && continue
           rm -f /tmp/ota_srv_$p.log
           iperf3 -s -p $p -D --logfile /tmp/ota_srv_$p.log || echo "  !! could not start the server on $p"
         done
         pgrep -af "[i]perf3 -s" | sed "s/^/  upf: /"' </dev/null
    echo "Servers up on the UPF (10.45.0.1), ports 5201-$((5200 + N)). On each device (ssh / Termux):"
    I=0
    echo "$MAP" | while IFS='=' read -r ip n; do
      I=$((I + 1))
      echo "  UE $n ($ip):  iperf3 -c 10.45.0.1 -p $((5200 + I)) -R -t 600 -C cubic"
    done
    echo "  DL: keep -R (the UPF sends; -C picks its congestion control). UL: drop -R."
    echo "  UDP backlog: -u -b 100M. A second flow to one UE (demo 3's video): -p $((5200 + N)) -b 2M."
    ;;

  start)
    if [ -z "$UDP" ]; then
      upf "sysctl -n net.ipv4.tcp_available_congestion_control" | grep -qw "$CC" || {
        echo "ERROR: '$CC' is not available in the kernel. Load it on the HOST (k3d shares the kernel):"
        echo "  sudo modprobe tcp_$CC && echo tcp_$CC | sudo tee /etc/modules-load.d/tcp_$CC.conf"; exit 1; }
    fi
    sel | while read -r ip n; do
      P=$((5200 + ${ip##*.}))
      OPTS="-t $T"
      if [ -n "$UDP" ]; then OPTS="$OPTS -u -b $UDP"; else OPTS="$OPTS -C $CC"; [ -n "$RATE" ] && OPTS="$OPTS -b $RATE"; fi
      # reachability first: a dead server makes iperf3 exit silently under the backgrounded exec.
      # iperf3's control connection is TCP even with -u, so this check holds for UDP flows too.
      upf "timeout 3 bash -c '</dev/tcp/$ip/$P'" 2>/dev/null </dev/null ||
        { echo "  !! UE $n: no iperf3 server at $ip:$P -- run 'bash $0 servers' lines on the UE first"; continue; }
      upf 'rm -f /tmp/ota_dl_ue'"$n"'.log' </dev/null
      upf_bg iperf3 -c "$ip" -p "$P" $OPTS --logfile /tmp/ota_dl_ue$n.log
      echo "  UE $n: DL $([ -n "$UDP" ] && echo "UDP $UDP" || echo "TCP $CC${RATE:+ @$RATE}") -> $ip:$P (/tmp/ota_dl_ue$n.log on the UPF)"
      if [ -n "$VIDEO" ]; then
        VP=$((5400 + ${ip##*.}))
        upf "timeout 3 bash -c '</dev/tcp/$ip/$VP'" 2>/dev/null </dev/null ||
          { echo "  !! UE $n: no server at $ip:$VP for --video -- second 'iperf3 -s -p $VP' on the UE"; continue; }
        upf 'rm -f /tmp/ota_video_ue'"$n"'.log' </dev/null
        upf_bg iperf3 -c "$ip" -p "$VP" -C cubic -b "$VIDEO" -t "$T" --logfile /tmp/ota_video_ue$n.log
        echo "  UE $n: video TCP @$VIDEO -> $ip:$VP (/tmp/ota_video_ue$n.log)"
      fi
    done
    echo "status: bash $0 status    stop: bash $0 stop"
    ;;

  status)
    # device-driven flows: the UPF servers' logs, one per port
    upf 'for f in /tmp/ota_srv_*.log; do
           [ -f "$f" ] || continue
           p=${f##*_srv_}; p=${p%.log}
           L=$(grep -E "bits/sec" "$f" 2>/dev/null | tail -1)
           [ -n "$L" ] && echo "  port $p: $(echo "$L" | grep -oE "[0-9.]+ [KMG]?bits/sec" | tail -1)"
         done
         S=$(pgrep -c -f "[i]perf3 -s"); echo "  $S server(s) on the UPF"' </dev/null
    # UPF-driven flows (start): the client logs
    sel | while read -r ip n; do
      for f in dl video; do
        L=$(upf "tail -2 /tmp/ota_${f}_ue$n.log 2>/dev/null | grep -E 'bits/sec' | tail -1" </dev/null)
        [ -n "$L" ] && echo "  UE $n $f: $(echo "$L" | awk '{print $(NF-2), $(NF-1)}')  ($ip)"
      done
    done
    upf 'pgrep -af "[i]perf3 -c" | sed "s/^/  upf client: /"; true' </dev/null
    ;;

  stop)  # only --ue N reaches here; the full stop ran before the UE map was needed
    sel | while read -r ip n; do upf "pkill -9 -f 'iperf3 -c $ip'; true" </dev/null; done
    echo "stopped UE $ONLY's flows"
    ;;

  -h|--help) usage 0 ;;
  *) echo "unknown command $CMD"; usage ;;
esac
