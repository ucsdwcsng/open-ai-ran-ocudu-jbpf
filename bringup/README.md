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

The E3Controller needs the slot service model (RAN function 3). It is kept in this repository as two patches on
Northeastern's `wineslab/E3Controller` (`bringup/e3controller/`):

```bash
bringup/get_e3controller.sh               # clones ../E3Controller at the base commit and applies the patches
bringup/build_e3controller.sh             # -> ../E3Controller/out/bin/e3_controller
```

The dApp side needs libe3's Python binding:

```bash
python3 -m venv bringup/edgeric/.venv
bringup/edgeric/.venv/bin/pip install numpy libe3py==0.4.0
bringup/edgeric/.venv/bin/pip install torch --index-url https://download.pytorch.org/whl/cpu   # RL scheduler, training, 7 of the tests
```

Once per build of the gNB, let it run its threads at real-time priority (a rebuild clears this):

```bash
sudo setcap cap_sys_nice+ep build/apps/gnb/gnb
```

```bash
bringup/build_codelets.sh                 # rt_report, rt_ctrl_pass, rt_outcome (and the jrtc ones)
docker compose -f bringup/core/docker-compose.yml build        # the Open5GS core image, once (about 10 minutes)
bringup/run_e3_stack.sh start             # core, E3Controller, then the gNB on the X410 (it transmits)
export EDGERIC_RT_APP_DIR=$PWD/bringup/edgeric/bridge          # where rt_wire.py is
cd bringup/edgeric/muapp_host
# What arrives, and what the gNB does with one control per report:
taskset -c 17 ../.venv/bin/python tools/e3_probe.py --seconds 10 --send --lead 2
# A scheduler (it sends controls only when the cell has UEs):
taskset -c 17 ../.venv/bin/python muapps/sched_muapp.py --scheduler maxweight --transport e3 --lead 2
bringup/run_e3_stack.sh stop              # from the repository root
```

- **Start order and checks.** `start` brings up the core, loads the subscribers, starts the controller and the
  gNB, and fails unless the gNB prints `N2: Connection to AMF`. `start --no-core` skips the core.
- **Subscribers.** `~/.config/edgeric-ota/sims-314370.conf`, one `IMSI K OPc [static IP]` per line; it holds keys
  and stays outside the repository. The core serves PLMN 314370, TAC 1, DNN `internet`
  (`core/open5gs/open5gs.env`).
- **Cores.** This machine has ten fast cores (5-9, 15-19) and ten slow ones. On a slow core the gNB's threads
  cannot keep up with the radio: it prints `Late: ...` every second and controls miss their slots. The script
  keeps the gNB on fast cores (`GNB_CORES`, default `5-9,15-16`) and leaves 18 and 19 to the controller and 17 to
  a dApp. A healthy run prints no `Late:` lines in `run/gnb.out`.
- **Settling.** The radio reports a few late transmissions in the first 30 s after `start`. Measure after that.
- **Codelets.** The controller loads the three codelets when the first dApp subscribes and unloads them when the
  last one leaves. `e3/e3_controller.yml` lists them under `slot_sm:`.

### Add a telemetry stream or a kind of control

Neither needs a change to the controller or to the service model:

1. Write a codelet on the gNB hook you need. A telemetry codelet writes fixed-size messages to an output channel
   (`rt_outcome.cpp` is the shortest example); a control codelet reads fixed-size messages from an input channel
   and hands them to the gNB (`rt_ctrl_pass.cpp`).
2. Add it to `slot_sm.codelets` in `e3/e3_controller.yml` with a telemetry id or a control id and the message size.
3. In the dApp, read the stream by its telemetry id, or send with `RtE3.send_control(control_id, payload)`.

The controller checks the 8-byte envelope and the size and passes the rest unread. `rt_ctrl_pass` copies the gNB's
own actuation record, so a new kind of actuation for the slot mailbox needs gNB support for that kind and nothing
in between: today the gNB knows kind 0 (DL weights) and reports any other as invalid.

### Benchmark

```bash
cd bringup/edgeric/muapp_host
taskset -c 17 ../.venv/bin/python tools/e3_bench.py --leads 1,2,3 --seconds 20 --out e3_bench.csv --raw e3_bench_raw.csv
```

It needs the running stack and no UE. For each lead (slots between the report and the target slot) it sends one
control per DL slot and writes one row: reports received and lost, report-to-dApp delay, the gNB's verdicts, and
how much time each applied control had left before its slot (`tools/e3_bench.py` documents every column).

On this bench, with an empty cell, the gNB on fast cores and the controller polling on its own core (20 s per
lead, 28 000 controls each, no report lost):

| Lead | Applied | Missed | Report to dApp, median / p99 | Time left before the slot, 1st percentile / median |
|---|---|---|---|---|
| 1 | 76.3% | 23.7% | 178 / 643 us | 91 / 348 us |
| 2 | 99.0% | 1.0% | 190 / 667 us | 295 / 803 us |
| 3 | 100% | 0% | 259 / 669 us | 794 / 1288 us |

These are from one run without UEs: with UEs the scheduler and the dApp do more work per slot.

### Monitoring feed

```bash
docker compose -f bringup/monitoring/docker-compose.yml up -d            # VictoriaMetrics on 127.0.0.1:8428
VM_URL=http://127.0.0.1:8428/write taskset -c 17 ../.venv/bin/python muapps/sched_muapp.py --scheduler maxweight --transport e3
curl -s 'http://127.0.0.1:8428/api/v1/query?query=edgeric_rt_outcome_applied'
```

The scheduler dApp pushes a summary every 100 ms: `edgeric_rt` (cell: throughput, share of DL slots with a
control in force, report-to-action delay, and on E3 the verdict counts `outcome_*`) and `edgeric_rt_ue` (per UE:
throughput, CQI, backlog, weight, PRBs). This feed is one-way and slower than the control loop by design.

### Tests

```bash
(cd bringup/edgeric/muapp_host && EDGERIC_RT_APP_DIR=$PWD/../bridge ../.venv/bin/python tests/test_muapp.py)   # 33 tests, no gNB
# In ../E3Controller: the slot service model's envelope check (also built by cmake -DE3C_BUILD_TESTS=ON)
g++ -std=c++17 -Isrc tests/test_slot_sm.cpp -o /tmp/test_slot_sm && /tmp/test_slot_sm
```

## What is here

| Path | What | From |
|---|---|---|
| `ota/gnb_ota_tdd_n41_20mhz.yml` | The cell: n41, NR-ARFCN 503004, 20 MHz TDD, PLMN 314370. Its `jbpf:` section moved to the two files below; the AMF and N3 addresses are still the k3d testbed's | edgeric-ocudu-jbpf `ota/` |
| `ota/jbpf_jrtc.yml`, `ota/jbpf_e3.yml` | The `jbpf:` section for each controller | the cell file; `README_JBPF.md` section 4 |
| `ota/ru_x410.yml` | The X410 on this bench: daughterboard 1, RF channel 1 (sub-6 antennas), 30.72 MS/s, external 10 MHz | new; the gNB starts on it, no UE has attached yet |
| `ota/no_core.yml` | Runs the gNB with no 5G core (`run_e3_stack.sh start --no-core`) | new |
| `ota/core_docker.yml` | Points the gNB at the docker core below | new |
| `core/` | Open5GS 2.7.0 in one container (docker compose), serving PLMN 314370 / TAC 1; PLMN, TAC and DNN come from `core/open5gs/open5gs.env`. Without the web UI | edgeric-ocudu-jbpf `docker-compose.yml` and `open5gs/` |
| `monitoring/docker-compose.yml` | VictoriaMetrics for the monitoring feed | new |
| `e3/e3_controller.yml` | The E3Controller's configuration for this cell, with the slot service model's codelet list | new |
| `e3controller/`, `get_e3controller.sh` | The slot service model as patches on `wineslab/E3Controller` at `2a2545b`, and the script that clones it and applies them | new |
| `run_e3_stack.sh` | Starts and stops the core, the E3Controller and the gNB (logs in `run/`) | new |
| `ota/saved/`, `ota/sims.conf` | The dashboard's saved cell/radio sets (B210) and the SIM list template | edgeric-ocudu-jbpf `ota/` |
| `edgeric/codelets/` | `rt_report`, `rt_ctrl` (v1), `rt_ctrl_mbx` (v2, slot mailbox), their wire header and codelet-set YAMLs, plus the shared makefiles and `utils/` they build with | open-ai-ran-tutorial, branch `ocudu-26.10`, `jrtc-apps/codelets/` |
| `edgeric/codelets/edgeric_rt/rt_outcome.cpp` | Sends out the gNB's verdict on each actuation (hook `mac_sched_slot_control_applied`) | new |
| `edgeric/codelets/edgeric_rt/rt_ctrl_pass.cpp` | The control codelet of the E3 path: hands each actuation to the slot mailbox as it arrived, whatever its kind | new |
| `edgeric/muapp_host/edgeric_rt/rte2.py` | Has a second transport, `RtE3`: the same client over E3AP (`--transport e3`) | edgeric-ocudu-jbpf, extended |
| `edgeric/muapp_host/tools/e3_probe.py` | Subscribes to the slot service model and prints what arrives; `--send` sends a control per report, `--kind` and `--bad-envelope` send ones that must be refused | new |
| `edgeric/muapp_host/tools/e3_bench.py` | The benchmark above | new |
| `edgeric/bridge/` | The jrtc xApp `rt_bridge` and its wire format (`rt_wire.py`, which the dApps also use): the piece the E3 relay replaces | edgeric-ocudu-jbpf `jrtc-apps/jrtc_apps/edgeric_rt/` |
| `edgeric/muapp_host/` | muApps (`sched_muapp.py`, `train_ppo.py`, `eval.py`), the `edgeric_rt` library, trained PPO models, the container Dockerfile | edgeric-ocudu-jbpf `edgeric-rt/` at its HEAD |
| `scripts/` | `setup_ota.sh`, `edgeric_rt.sh`, `edgeric_muapp.sh`, `traffic_ota.sh`, `status.sh`: reference only, they assume the k3d cluster, jrtc and that repository's layout | edgeric-ocudu-jbpf `scripts/` |
| `open5gs/values-5g.yaml` | Core Helm values that serve PLMN 314370 | edgeric-ocudu-jbpf `open5gs/` |

## Not here

- The E3Controller's source. `e3controller/` holds only our two patches on it (the slot service model:
  `src/e3sm/slot_relay.*`, `src/e3sm/sm_slot/`); `get_e3controller.sh` fetches the rest from Northeastern.
- A run with a UE. The fast loop has run against the gNB with an empty cell only: no UE has attached to this
  core or this radio configuration, and no scheduler has weighted a real UE over E3.
- jrtc. The k3d cluster of edgeric-ocudu-jbpf provides it.
