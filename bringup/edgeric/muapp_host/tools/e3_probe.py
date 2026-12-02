#!/usr/bin/env python3
"""Probe the E3Controller's slot service model: subscribe, count what arrives, optionally send actions.

    EDGERIC_RT_APP_DIR=bringup/edgeric/bridge python tools/e3_probe.py [--seconds 10] [--send] [--lead 1] [--hold 0]
                                                                       [--kind 0] [--bad-envelope]

Prints one line per second: reports received, RANtime gaps, the gNB's status of each slot (NONE/HIT/HOLD), the six
counters of the newest report, and the outcomes by result. --send sends one action per report, to the first DL slot
`lead` TTIs ahead, with weight 1 for every UE of the report (for du_ue_index 0 when the cell has no UE: the gNB's
mailbox applies an action for a UE it does not know, and the scheduler then has nobody to serve).

--kind N sends the actuations with kind N instead of DL weights (0): the gNB must report every one of an unknown
kind as invalid. --bad-envelope sends them with a wrong magic: the controller must refuse every one, so none
reaches the gNB (rx stays where it was).
"""

import argparse
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from edgeric_rt import rte2  # noqa: E402


def send(rt, rep, weights, args):
    """rt.send() for DL weights; otherwise the same actuation with the kind or the envelope changed."""
    if args.kind == rte2.W.KIND_DL_UE_WEIGHTS and not args.bad_envelope:
        rt.send(rep, weights, hold=args.hold)
        return
    target = rt.target_tti(rep, None)
    if target is None:
        return
    rt.seq = (rt.seq + 1) & 0xFFFFFFFF
    msg = rte2.W.encode_actuation(rt.seq, target, int(rep["ran_tti"]), sorted(weights.items()), hold=args.hold,
                                  t_src_report_ns=int(rep["t_report_ns"]), t_sent_ns=rte2.now_ns(), kind=args.kind)
    if args.bad_envelope:
        hdr = rte2.E3_HDR.pack(rte2.E3_MAGIC ^ 0xFFFF, rte2.E3_VERSION, 0, rte2.E3_CONTROL_SLOT, len(msg))
        rt.s.send_control(rte2.E3_RAN_FUNCTION, rte2.E3_CONTROL_SLOT, hdr + msg)
        rt.sent += 1
    else:
        rt.send_control(rte2.E3_CONTROL_SLOT, msg)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--seconds", type=float, default=10.0)
    ap.add_argument("--send", action="store_true")
    ap.add_argument("--lead", type=int, default=1)
    ap.add_argument("--hold", type=int, default=0)
    ap.add_argument("--kind", type=int, default=rte2.W.KIND_DL_UE_WEIGHTS)
    ap.add_argument("--bad-envelope", action="store_true")
    args = ap.parse_args()

    rt = rte2.RtE3(lead=args.lead)
    print(f"[probe] subscribed: telemetry {rt.telemetry}, controls {rt.controls}", flush=True)
    t_end = time.monotonic() + args.seconds
    t_line = time.monotonic() + 1.0
    status = [0, 0, 0]
    reports = lost = sent = 0
    lat = []
    newest = None
    try:
        while time.monotonic() < t_end:
            reps = rt.poll(timeout=0.2)
            for rep in reps:
                status[min(int(rep["act_status"]), 2)] += 1
            if reps:
                newest = reps[-1]
                lat.append((rte2.now_ns() - int(newest["t_report_ns"])) / 1e3)
                if args.send:
                    ues = rte2.ues_of(newest)
                    w = {int(u["du_ue_index"]): 1 for u in ues} or {0: 1}
                    send(rt, newest, w, args)
            if time.monotonic() >= t_line and newest is not None:
                t_line += 1.0
                lat.sort()
                med = lat[len(lat) // 2] if lat else 0.0
                p99 = lat[min(len(lat) - 1, int(len(lat) * 0.99))] if lat else 0.0
                oc = " ".join(f"{n} {c}" for n, c in zip(rte2.OUTCOME_NAMES, rt.outcome_counts))
                print(f"[probe] reports {rt.reports - reports:5d} lost {rt.lost - lost:4d} lazy {rt.lazy_ric:6d} | "
                      f"RANtime {int(newest['ran_tti'])} ues {int(newest['ue_count'])} | "
                      f"NONE {status[0]} HIT {status[1]} HOLD {status[2]} | sent {rt.sent - sent} | "
                      f"gNB counters rx {int(newest['n_rx'])} late {int(newest['n_late'])} early "
                      f"{int(newest['n_early'])} overwritten {int(newest['n_overwritten'])} bad {int(newest['n_bad'])} "
                      f"hit {int(newest['n_hit'])} | outcomes: {oc} | report->dApp us median {med:.0f} p99 {p99:.0f}",
                      flush=True)
                reports, lost, sent = rt.reports, rt.lost, rt.sent
                status = [0, 0, 0]
                lat = []
    finally:
        rt.close()


if __name__ == "__main__":
    main()
