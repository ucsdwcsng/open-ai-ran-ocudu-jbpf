# Deploy glue (k3d / Janus testbed)

Runtime configs for bringing the jbpf-enabled OCUDU gNB up on the Janus k3d testbed.

- `gnb_ocudu_tdd.yml`    — 1-UE point-to-point ZMQ, TDD n78 20 MHz.
- `gnb_ocudu_broker.yml` — 4-UE broker mode (ZMQ tx 2101 / rx 2100).
- `gnb_ocudu_jbpf.yml`   — broker config + `jbpf:` IPC section (`jbpf_ipc_mem_name: jrt_controller`,
  `jbpf_enable_lcm_ipc: 1`) so the gNB attaches to a jrt-controller.
- `ephem_jbpf.json`      — `kubectl patch` body adding the jbpf gNB as an ephemeral container in the
  gNB pod with the jbpf IPC volume mounts (dshm→/dev/shm, varjbpf→/tmp/jbpf, jbpf-protobuf).
- `fwd.py`               — jrtc-ctl `127.0.0.1:30450` → gNB proxy forwarder (run in the jrtc pod).

The OAI nr-UE side (build + 4-UE ZMQ broker + netns) lives in the `duranta-oai-ue/` folder of the
parent testbed repo.
