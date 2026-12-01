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

## What is here

| Path | What | From |
|---|---|---|
| `ota/gnb_ota_tdd_n41_20mhz.yml` | The cell: n41, NR-ARFCN 503004, 20 MHz TDD, PLMN 314370. Its `jbpf:` section moved to the two files below; the AMF and N3 addresses are still the k3d testbed's | edgeric-ocudu-jbpf `ota/` |
| `ota/jbpf_jrtc.yml`, `ota/jbpf_e3.yml` | The `jbpf:` section for each controller | the cell file; `README_JBPF.md` section 4 |
| `ota/ru_x410.yml` | The X410 on this bench: daughterboard 1 (sub-6 antennas), 30.72 MS/s, external 10 MHz | new; not yet run on the device |
| `ota/saved/`, `ota/sims.conf` | The dashboard's saved cell/radio sets (B210) and the SIM list template | edgeric-ocudu-jbpf `ota/` |
| `edgeric/codelets/` | `rt_report`, `rt_ctrl` (v1), `rt_ctrl_mbx` (v2, slot mailbox), their wire header and codelet-set YAMLs, plus the shared makefiles and `utils/` they build with | open-ai-ran-tutorial, branch `ocudu-26.10`, `jrtc-apps/codelets/` |
| `edgeric/bridge/` | The jrtc xApp `rt_bridge` and its wire format: the piece an E3 relay replaces | edgeric-ocudu-jbpf `jrtc-apps/jrtc_apps/edgeric_rt/` |
| `edgeric/muapp_host/` | muApps (`sched_muapp.py`, `train_ppo.py`, `eval.py`), the `edgeric_rt` library, trained PPO models, the container Dockerfile | edgeric-ocudu-jbpf `edgeric-rt/` at its HEAD |
| `scripts/` | `setup_ota.sh`, `edgeric_rt.sh`, `edgeric_muapp.sh`, `traffic_ota.sh`, `status.sh`: reference only, they assume the k3d cluster, jrtc and that repository's layout | edgeric-ocudu-jbpf `scripts/` |
| `open5gs/values-5g.yaml` | Core Helm values that serve PLMN 314370 | edgeric-ocudu-jbpf `open5gs/` |

## Not here

- An EdgeRIC service model or relay in the E3Controller, and an E3 dApp in front of the muApps. With the
  E3Controller as controller, nothing yet carries the slot report out or an actuation in.
- A core. The k3d cluster of edgeric-ocudu-jbpf provides Open5GS and jrtc.
