# OCUDU 26.10 + jbpf for the open-ai-ran tutorial

This is the gNB of the [open-ai-ran tutorial](https://github.com/ucsdwcsng/open-ai-ran-tutorial). It is
[ocudu-e3](https://github.com/wineslab/ocudu-e3) (Northeastern's ocudu-janus: OCUDU 26.10 with jbpf and the E3 hooks),
plus three things:

- the UCSD/TAMU hooks and the EdgeRIC-RT slot mailbox: branch `ucsd/hooks-on-e3`, our pull request to ocudu-e3;
- ZMQ `ipc://` sockets for the radio, which the tutorial's broker uses;
- this tutorial glue: `build.sh`, `docker/jbpf.Dockerfile`, `deploy/`.

The jbpf build, the gNB `jbpf:` configuration and Northeastern's hooks are ocudu-e3's. See
[README_JBPF.md](README_JBPF.md) for those.

## Hooks

| Group | Hooks |
|---|---|
| ocudu-e3 (E3) | `capture_xran_packet` (UL; this branch adds DL), `capture_uplane_iq`, `capture_uplink_slot`, `sched_prb_block` |
| RLC / PDCP telemetry | 17 RLC, 15 PDCP |
| MAC scheduler telemetry | 13 (UE lifecycle, BSR, PHR, MAC CE, buffer state, UCI, SRS, CRC, HARQ) |
| Control plane telemetry | RRC 6, NGAP 3, E1AP 7, CU-CP and DU UE managers 6 |
| FAPI P7 telemetry | 9 (the codelet payload layouts still need updating for OCUDU's FAPI structs) |
| Control | `rlc_dl_ctrl` (RLC DL buffer size), `pdcp_dl_sdu_segment` (L4S ECN), `mac_sched_dl_ctrl` (PRB share), `mac_sched_dl_mcs_ctrl` (per-UE MCS) |
| EdgeRIC-RT | `mac_sched_slot_ctrl`, `mac_sched_slot_report`, `mac_sched_slot_control_applied` (slot-mailbox outcomes) |

Every hook is behind `ENABLE_JBPF` / `JBPF_ENABLED`, and every control hook is a no-op unless a codelet answers.

## Build

```bash
./init_modules.sh && git submodule update --init --recursive external/jbpf   # jbpf and its 3p submodules
./apply_jbpf_patches.sh
./build.sh                                   # -> ocudu-gnb-jbpf:local (Ubuntu 24.04, clang 18)
```

To build on the host instead, configure with `-DENABLE_JBPF=ON -DENABLE_ZEROMQ=ON`. Then build jbpf's libraries first,
because jbpf stages its headers while it builds them: `ninja jbpf_mem_mgmt jbpf_io jbpf && ninja gnb`. On a host
that has GCC 14's directory but only libstdc++ 13, add `--gcc-install-dir=/usr/lib/gcc/x86_64-linux-gnu/13` to the
clang flags.

## Run

- **The clock:** `JBPF_TIME_CLOCK=realtime` must be set in the gNB's environment. `docker/jbpf.Dockerfile` sets it.
  ocudu-e3 makes `jbpf_time_get_ns()` monotonic for its E3 latency path, but the tutorial's telemetry codelets and
  xApps use those stamps as wall-clock time.
- **EdgeRIC-RT** runs both control codelets: `rt_ctrl` (v1), and `rt_ctrl_mbx` (v2, the slot mailbox), selected with
  `EDGERIC_RT_CTRL=mbx scripts/edgeric_rt.sh load`.
