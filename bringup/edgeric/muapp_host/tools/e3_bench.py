#!/usr/bin/env python3
"""Benchmark the fast loop over E3: for each lead, how fast reports arrive and how many controls land.

    EDGERIC_RT_APP_DIR=bringup/edgeric/bridge taskset -c 17 python tools/e3_bench.py \
        [--leads 1,2,3] [--seconds 20] [--out bench.csv] [--raw bench_raw.csv]

For each lead it subscribes, lets the loop settle for one second, then for --seconds sends one control per target
slot: DL weights for the first DL slot `lead` slots after the newest report (weight 1 for every UE of the report,
or for UE index 0 when the cell is empty). It needs the stack of bringup/run_e3_stack.sh; a UE is not needed.

One row per lead goes to --out (and to the terminal):

  reports, lost            slot reports received, and reports missing from the RANtime sequence
  r2d_p50/p99/max_us       report -> dApp: from the gNB writing the report to the dApp reading it
  sent                     controls sent
  applied, missed, superseded, invalid, discarded
                           the gNB's verdict on them (applied = in force in exactly the target slot)
  applied_pct, missed_pct  share of the controls with a verdict
  no_verdict               controls with no verdict by the end of the run (should be 0)
  margin_p1/p50_us         applied controls: from the dApp sending it to the start of its target slot, i.e. how
                           much time was left. The 1st percentile is the tight end.
  loop_p50/p99_us          report -> control sent, in the dApp (the decision here is trivial, so this is overhead)

--raw writes one row per control: request id, lead, target slot, result, t_report_ns, t_sent_ns, t_slot_ns.
"""

import argparse
import csv
import os
import sys
import time

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from edgeric_rt import rte2  # noqa: E402

FIELDS = ["lead", "seconds", "reports", "lost", "r2d_p50_us", "r2d_p99_us", "r2d_max_us", "sent", "applied",
          "missed", "superseded", "invalid", "discarded", "applied_pct", "missed_pct", "no_verdict",
          "margin_p1_us", "margin_p50_us", "loop_p50_us", "loop_p99_us"]
# "expired" is not a verdict on delivery: it ends an applied control's time in force.
VERDICTS = ("applied", "missed", "superseded", "invalid", "discarded")


def pct(values, q):
    return float(np.percentile(values, q)) if len(values) else float("nan")


def run_lead(lead, seconds, raw):
    rt = rte2.RtE3(lead=lead)
    sent = {}  # request id -> (target, t_report_ns, t_sent_ns)
    verdict = {}  # request id -> (result name, t_slot_ns)
    r2d, loop = [], []
    last_target = None
    try:
        t_settle = time.monotonic() + 1.0
        while time.monotonic() < t_settle:
            rt.poll(timeout=0.2)
        rt.take_outcomes()
        reports0, lost0 = rt.reports, rt.lost
        t_end = time.monotonic() + seconds
        while time.monotonic() < t_end:
            reps = rt.poll(timeout=0.2)
            if not reps:
                continue
            newest = reps[-1]
            t_report = int(newest["t_report_ns"])
            r2d.append((rte2.now_ns() - t_report) / 1e3)
            target = rt.target_tti(newest)
            if target is None or target == last_target:
                continue
            last_target = target
            ues = rte2.ues_of(newest)
            seq, _ = rt.send(newest, {int(u["du_ue_index"]): 1 for u in ues} or {0: 1})
            if seq is not None:
                t_sent = rte2.now_ns()
                sent[seq] = (target, t_report, t_sent)
                loop.append((t_sent - t_report) / 1e3)
        reports, lost = rt.reports - reports0, rt.lost - lost0
        # The verdicts of the last controls arrive within a few slots.
        t_tail = time.monotonic() + 0.5
        while time.monotonic() < t_tail:
            rt.poll(timeout=0.1)
        for _slot, _target, t_slot_ns, request_id, result, _kind, _cell, _pad in rt.take_outcomes():
            name = rte2.OUTCOME_NAMES[result] if result < len(rte2.OUTCOME_NAMES) else "invalid"
            if request_id in sent and name in VERDICTS:
                verdict[request_id] = (name, t_slot_ns)
    finally:
        rt.close()

    counts = {v: sum(1 for name, _ in verdict.values() if name == v) for v in VERDICTS}
    judged = sum(counts.values())
    margin = [(verdict[s][1] - sent[s][2]) / 1e3 for s in verdict if verdict[s][0] == "applied"]
    for s, (target, t_report, t_sent) in sent.items():
        name, t_slot = verdict.get(s, ("none", 0))
        raw.append((s, lead, target, name, t_report, t_sent, t_slot))
    row = dict(lead=lead, seconds=seconds, reports=reports, lost=lost, r2d_p50_us=pct(r2d, 50),
               r2d_p99_us=pct(r2d, 99), r2d_max_us=max(r2d) if r2d else float("nan"), sent=len(sent), **counts,
               applied_pct=100.0 * counts["applied"] / judged if judged else float("nan"),
               missed_pct=100.0 * counts["missed"] / judged if judged else float("nan"),
               no_verdict=len(sent) - len(verdict), margin_p1_us=pct(margin, 1), margin_p50_us=pct(margin, 50),
               loop_p50_us=pct(loop, 50), loop_p99_us=pct(loop, 99))
    return {k: (round(v, 1) if isinstance(v, float) else v) for k, v in row.items()}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--leads", default="1,2,3")
    ap.add_argument("--seconds", type=float, default=20.0)
    ap.add_argument("--out", default="e3_bench.csv")
    ap.add_argument("--raw", help="also write one row per control to this file")
    args = ap.parse_args()

    rows, raw = [], []
    for lead in [int(x) for x in args.leads.split(",")]:
        row = run_lead(lead, args.seconds, raw)
        rows.append(row)
        print(" ".join(f"{k}={row[k]}" for k in FIELDS), flush=True)
        time.sleep(1.0)  # the controller unloads and reloads the codelets between runs
    with open(args.out, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=FIELDS)
        w.writeheader()
        w.writerows(rows)
    if args.raw:
        with open(args.raw, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["request_id", "lead", "target_tti", "result", "t_report_ns", "t_sent_ns", "t_slot_ns"])
            w.writerows(raw)
    print(f"[bench] wrote {args.out}" + (f" and {args.raw}" if args.raw else ""))


if __name__ == "__main__":
    main()
