# Bring-up files: EdgeRIC on the 26.10 gNB, n41 / PLMN 314370, X410

Everything outside OCUDU's own tree that is needed to build this gNB and connect EdgeRIC to it, with either
controller: jrtc (the working EdgeRIC-RT loop) or the E3Controller (the E3 stack). Nothing here changes the gNB
sources.

## Build

| Step | Command | Result |
|---|---|---|
| jbpf sources | `git submodule update --init --recursive external/jbpf && ./apply_jbpf_patches.sh` | patched `external/jbpf` |
| gNB | `bringup/build_gnb.sh [--tests]` | `build/apps/gnb/gnb` (UHD + ZMQ + jbpf); `--tests` runs the EdgeRIC scheduler tests |
| E3Controller | `bringup/build_e3controller.sh` | `../E3Controller/out/bin/e3_controller` |
| EdgeRIC codelets | `bringup/build_codelets.sh` | `edgeric/codelets/edgeric_rt/{rt_report,rt_ctrl,rt_ctrl_mbx}.o` |

The gNB and the E3Controller build in a container (`docker/builder.Dockerfile`) against the host's UHD 4.10 in
`/usr/local`, which is the UHD that matches this bench's X410. OCUDU's Dockerfiles install Ubuntu's UHD 4.6. Build
the gNB and the E3Controller one after the other, never together: jbpf builds part of itself in its source tree.

The E3Controller is cloned next to this repository (`../E3Controller`, with its `libe3` submodule). With it there,
the gNB's configure step checks that the four shared E3 headers in `ocudu_janus/e3/` match it.

To run the gNB on the host, the host needs the run-time libraries the container has:
`sudo apt-get install -y libyaml-cpp0.8` (the only one missing on this bench). With
`libsctp-dev libyaml-cpp-dev libmbedtls-dev libgtest-dev ninja-build lld` as well, `bringup/build_gnb.sh --host`
builds in the same build directory without the container.

## Run

```bash
doota close sdr                                   # the doota daemon holds the X410; doota open sdr gives it back
cd bringup/ota
# jrtc as controller (start jrtc first):
JBPF_TIME_CLOCK=realtime ../../build/apps/gnb/gnb -c gnb_ota_tdd_n41_20mhz.yml -c ru_x410.yml -c jbpf_jrtc.yml
# E3Controller as controller (start it first):
../../build/apps/gnb/gnb -c gnb_ota_tdd_n41_20mhz.yml -c ru_x410.yml -c jbpf_e3.yml
```

A gNB attaches to one controller only. `gnb ... --dryrun` checks that the files parse.

## Run the fast loop on E3

The E3Controller needs the slot service model (RAN function 3): branch `edgeric-slot-sm` of `../E3Controller`,
built with `bringup/build_e3controller.sh`. The dApp side needs libe3's Python binding:

```bash
python3 -m venv bringup/edgeric/.venv
bringup/edgeric/.venv/bin/pip install numpy libe3py==0.4.0     # torch as well, for the RL scheduler and training
```

```bash
bringup/build_codelets.sh                 # rt_report, rt_ctrl_mbx, rt_outcome
bringup/run_e3_stack.sh start             # E3Controller, then the gNB on the X410 with no core (it transmits)
export EDGERIC_RT_APP_DIR=$PWD/bringup/edgeric/bridge          # where rt_wire.py is
# What arrives, and what the gNB does with one action per report:
bringup/edgeric/.venv/bin/python bringup/edgeric/muapp_host/tools/e3_probe.py --seconds 10 --send --lead 1
# A scheduler (it sends actions only when the cell has UEs):
(cd bringup/edgeric/muapp_host && ../.venv/bin/python muapps/sched_muapp.py --scheduler maxweight --transport e3)
bringup/run_e3_stack.sh stop
```

The controller loads the three codelets when the first dApp subscribes and unloads them when the last one leaves.
`e3/e3_controller.yml` lists them under `slot_sm:`; a new telemetry stream is a codelet plus an entry there.

## What is here

| Path | What | From |
|---|---|---|
| `ota/gnb_ota_tdd_n41_20mhz.yml` | The cell: n41, NR-ARFCN 503004, 20 MHz TDD, PLMN 314370. Its `jbpf:` section moved to the two files below; the AMF and N3 addresses are still the k3d testbed's | edgeric-ocudu-jbpf `ota/` |
| `ota/jbpf_jrtc.yml`, `ota/jbpf_e3.yml` | The `jbpf:` section for each controller | the cell file; `README_JBPF.md` section 4 |
| `ota/ru_x410.yml` | The X410 on this bench: daughterboard 1, RF channel 1 (sub-6 antennas), 30.72 MS/s, external 10 MHz | new; the gNB starts on it, no UE has attached yet |
| `ota/no_core.yml` | Runs the gNB with no 5G core, for work on the gNB, codelets and controller | new |
| `e3/e3_controller.yml` | The E3Controller's configuration for this cell, with the slot service model's codelet list | new |
| `run_e3_stack.sh` | Starts and stops the E3Controller and the gNB (logs in `run/`) | new |
| `ota/saved/`, `ota/sims.conf` | The dashboard's saved cell/radio sets (B210) and the SIM list template | edgeric-ocudu-jbpf `ota/` |
| `edgeric/codelets/` | `rt_report`, `rt_ctrl` (v1), `rt_ctrl_mbx` (v2, slot mailbox), their wire header and codelet-set YAMLs, plus the shared makefiles and `utils/` they build with | open-ai-ran-tutorial, branch `ocudu-26.10`, `jrtc-apps/codelets/` |
| `edgeric/codelets/edgeric_rt/rt_outcome.cpp` | Sends out the gNB's verdict on each actuation (hook `mac_sched_slot_control_applied`) | new |
| `edgeric/muapp_host/edgeric_rt/rte2.py` | Has a second transport, `RtE3`: the same client over E3AP (`--transport e3`) | edgeric-ocudu-jbpf, extended |
| `edgeric/muapp_host/tools/e3_probe.py` | Subscribes to the slot service model and prints what arrives; `--send` sends an action per report | new |
| `edgeric/bridge/` | The jrtc xApp `rt_bridge` and its wire format (`rt_wire.py`, which the dApps also use): the piece the E3 relay replaces | edgeric-ocudu-jbpf `jrtc-apps/jrtc_apps/edgeric_rt/` |
| `edgeric/muapp_host/` | muApps (`sched_muapp.py`, `train_ppo.py`, `eval.py`), the `edgeric_rt` library, trained PPO models, the container Dockerfile | edgeric-ocudu-jbpf `edgeric-rt/` at its HEAD |
| `scripts/` | `setup_ota.sh`, `edgeric_rt.sh`, `edgeric_muapp.sh`, `traffic_ota.sh`, `status.sh`: reference only, they assume the k3d cluster, jrtc and that repository's layout | edgeric-ocudu-jbpf `scripts/` |
| `open5gs/values-5g.yaml` | Core Helm values that serve PLMN 314370 | edgeric-ocudu-jbpf `open5gs/` |

## Not here

- The slot service model itself: it is in `../E3Controller`, branch `edgeric-slot-sm` (`src/e3sm/slot_relay.*`,
  `src/e3sm/sm_slot/`).
- A run with a UE. The fast loop has run against the gNB with an empty cell only.
- A core. The k3d cluster of edgeric-ocudu-jbpf provides Open5GS and jrtc.
