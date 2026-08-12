# OCUDU + jbpf

This branch integrates the [jbpf](https://github.com/microsoft/jbpf/) userspace-eBPF
framework into the [OCUDU](https://gitlab.com/ocudu/ocudu) gNB — the OCUDU analog of
[`xfoukas/srsRAN_Project_jbpf`](https://github.com/xfoukas/srsRAN_Project_jbpf) (srsRAN + jbpf).
It adds in-RAN **observability** (telemetry hooks) and **control** (a writable DL-scheduling hook)
that load/unload at runtime as jbpf codelets, driven by a [jrt-controller](https://github.com/microsoft/jrtc).

Everything is behind `-DENABLE_JBPF=on` and `#ifdef JBPF_ENABLED`; the default OCUDU build and
runtime behaviour are unchanged.

## What's here (3 commits on top of OCUDU `dev`)

1. **jbpf infra + `ENABLE_JBPF` CMake** — vendors `external/jbpf` (microsoft/jbpf), `srsran_jbpf`
   (hook specs, from srsRAN_Project_jbpf) and `include/srsran/jbpf` (hook contexts), and wires the
   CMake option. (jbpf is vendored the same way srsRAN_Project_jbpf ships it; can be moved to a
   submodule.)
2. **RAN hooks** — telemetry (RLC / PDCP / MAC-scheduler / NGAP / RRC / E1AP / OFH / DU / CU-CP /
   support) **plus the writable control hooks** `rlc_dl_ctrl` (dynamic RLC buffer management) and
   `pdcp_dl_sdu_segment` (L4S ECN marking), ported onto OCUDU's refactored tree.
3. **EdgeRIC DL scheduling control hooks** — `mac_sched_dl_ctrl` (PRB-share, in `intra_slice_scheduler`
   Stage 2) and `mac_sched_dl_mcs_ctrl` (per-UE DL MCS override, in `grant_params_selector`) + a
   per-slot `janus_ran_tti` counter, plus the gNB-side jbpf runtime init in `apps/gnb`.

## Build

```bash
./build.sh                 # -> ocudu-gnb-jbpf:local (Ubuntu 24.04 + clang-18)
# or directly:
cmake -GNinja -DCMAKE_BUILD_TYPE=Release -DENABLE_JBPF=on -DINITIALIZE_SUBMODULES=OFF \
      -DENABLE_ZEROMQ=ON -DENABLE_UHD=OFF -DENABLE_DPDK=OFF -DBUILD_TESTS=OFF ..
ninja ubpf jbpf-mimalloc jbpf_libck && ninja gnb   # jbpf 3p ExternalProjects first, then gnb
```

At runtime, enable IPC to a jrt-controller with a `jbpf:` section in the gNB YAML
(`jbpf_enable_ipc: 1`, `jbpf_ipc_mem_name: "jrt_controller"`, `jbpf_enable_lcm_ipc: 1`).

## Writable control hooks

Three writable (control) hooks let a codelet actuate the RAN at runtime. Each is a strict no-op
unless the codelet returns a value, so default behaviour is unchanged.

**`mac_sched_dl_ctrl`** (novel — upstream `srsRAN_Project_jbpf` doesn't have it) fires per candidate
UE in `intra_slice_scheduler::schedule_dl_newtx_candidates` Stage 2. The gNB fills
`jbpf_mac_sched_dl_ctrl_info` (rnti, tti, wideband CQI, pending DL bytes, current fair
`max_grant_size`); a codelet may return `new_rbs_valid` + `new_max_rbs`, which overrides
`max_grant_size` before `recommended_vrbs()`. That is EdgeRIC's weight→PRB-share actuation.

**`mac_sched_dl_mcs_ctrl`** (per-UE DL MCS override) fires at the PDSCH MCS-selection point in
`grant_params_selector::compute_newtx_required_mcs_and_prbs`, right after link adaptation picks the
MCS. The gNB fills `jbpf_mac_sched_dl_mcs_ctrl_info` (rnti, tti, cqi, mcs_table, `cur_mcs`); a codelet
may return `new_mcs_valid` + `new_mcs` to override the MCS used for this UE's grant (the PRB/TBS
calc then uses the overridden MCS).

**`rlc_dl_ctrl`** (dynamic RLC buffer management) fires in `rlc_tx_am_entity::handle_sdu`. The gNB
fills `jbpf_rlc_ctrl_info` (du_ue_index, rb_id, `cur_byte_limit`, backlog); a codelet returns
`new_byte_limit`, applied via `sdu_queue.set_byte_limit()`. The SDU queue's `byte_limit` is made
`std::atomic` under `JBPF_ENABLED` so an xApp can resize the DL RLC buffer per-bearer at runtime
(validated: a 16 KB cap drops SDUs at the setpoint).

**`pdcp_dl_sdu_segment`** does in-place L4S ECN marking of DL DRB segments in `pdcp_entity_tx`.

Validated on a 4-UE OCUDU testbed (OAI nr-UEs over ZMQ, Open5GS core): with a control codelet + xApp,
policy `fixed:20,1,1,1` steers the per-UE DL RB caps to 92/5/5/5. Telemetry (RLC/PDCP/MAC stats)
decodes on the jrt-controller; the writable `rlc_dl_ctrl` buffer-sizing hook caps the DL RLC queue.

## Attribution & licensing

- OCUDU sources keep their `BSD-3-Clause-Open-MPI` headers.
- `external/jbpf`, `srsran_jbpf`, `include/srsran/jbpf` are MIT (Microsoft / the jbpf project and
  `xfoukas/srsRAN_Project_jbpf`); their headers are retained. This work ports that integration to
  OCUDU's (newer, refactored) tree.
- Three small clang-compat tweaks were made to the vendored jbpf so its C compiles under OCUDU's
  clang-18 toolchain (see commit 1) — candidates for upstreaming to microsoft/jbpf.

## Caveat

The FAPI p7 telemetry hooks fire at the right points, but OCUDU's FAPI message structs differ from
the SDK-built codelets — those codelet payload layouts need updating before FAPI telemetry is
meaningful. The MAC/RLC/PDCP/NGAP/RRC telemetry and the scheduler control hook are fully validated.
</content>
