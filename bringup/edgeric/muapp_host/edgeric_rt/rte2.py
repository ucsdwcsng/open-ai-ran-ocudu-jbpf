"""RT-E2 client for EdgeRIC-RT muApps: per-TTI reports in, per-TTI actions out.

The TTI coupling follows the EdgeRIC paper (NSDI'24 §5.1.1, arXiv 2304.11199 §4.1):

  RANtime  the gNB's slot counter, carried in every report (ran_tti).
  RICtime  the RANtime of the last report this muApp has taken in.
  Lazy RAN (RANtime <= RICtime): no newer report yet. The muApp waits (poll() blocks).
  Lazy RIC (RANtime > RICtime + 1 when a batch is read): the muApp fell behind. It keeps every report for
           bookkeeping (rewards, logs) but acts only on the newest, and RICtime jumps to it.

An action is tagged with the RANtime of the slot it is for (the first DL slot >= `lead` TTIs after the
report; lead 1 is the paper's RANtime + 1). The rt_ctrl codelet applies it only in exactly that slot, and the
report of that slot echoes the action's seq with status HIT, which is how rewards are matched to actions.
"""

import os
import socket
import struct
import sys
import time
from collections import OrderedDict, deque

import numpy as np

APP_DIR = os.environ.get("EDGERIC_RT_APP_DIR", "/apps/edgeric_rt")
if APP_DIR not in sys.path:
    sys.path.insert(0, APP_DIR)
import rt_wire as W  # noqa: E402

UE_DTYPE = np.dtype([(f, "<u4") for f in W.UE_FIELDS])
REPORT_DTYPE = np.dtype(
    [(f, "<u8") for f in W.REPORT_FIELDS[:4]]
    + [(f, "<u4") for f in W.REPORT_FIELDS[4:25]]
    + [("ue_count", "<u2"), ("pad0", "<u2"), ("ue", UE_DTYPE, (W.MAX_UES,))]
)
assert REPORT_DTYPE.itemsize == W.REPORT_SIZE

SLOT_S = 0.5e-3  # 30 kHz SCS


def decode(buf):
    """Report bytes -> numpy record (fields as in rt_report.proto; ue[:ue_count] are the UEs)."""
    return np.frombuffer(buf, dtype=REPORT_DTYPE, count=1)[0]


def ues_of(rep):
    return rep["ue"][: min(int(rep["ue_count"]), W.MAX_UES)]


class RtE2:
    """Report socket (muapp.sock, bound here) and action socket (to the bridge's bridge.sock)."""

    def __init__(self, run_dir=None, lead=1):
        self.run_dir = run_dir or os.path.join(APP_DIR, "run")
        os.makedirs(self.run_dir, exist_ok=True)
        self.path = os.path.join(self.run_dir, "muapp.sock")
        self.bridge_path = os.path.join(self.run_dir, "bridge.sock")
        try:
            os.unlink(self.path)
        except FileNotFoundError:
            pass
        self.rx = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.rx.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8 << 20)
        self.rx.bind(self.path)
        os.chmod(self.path, 0o666)
        self.tx = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.tx.setblocking(False)
        self.lead = lead
        self.buf = bytearray(W.REPORT_SIZE + 64)

        self.ric_time = None
        self.seq = 0
        # Counters.
        self.reports = 0
        self.lazy_ric = 0  # reports read but not acted on: the muApp was behind
        self.lost = 0  # gaps in RANtime between consecutive reports (dropped before reaching the muApp)
        self.stale = 0  # reports not newer than RICtime (Lazy RAN: nothing new)
        self.restarts = 0  # RANtime went back: the gNB restarted
        self.sent = 0
        self.send_fail = 0

    def close(self):
        self.rx.close()
        self.tx.close()
        try:
            os.unlink(self.path)
        except OSError:
            pass

    def poll(self, timeout=1.0):
        """Block until at least one report arrives (Lazy RAN wait), then drain everything queued.

        Returns the reports oldest first as numpy records; [] on timeout. RICtime advances to the newest.
        """
        out = []
        self.rx.settimeout(timeout)
        try:
            n = self.rx.recv_into(self.buf)
        except socket.timeout:
            return out
        self._take(n, out)
        self.rx.setblocking(False)
        while True:
            try:
                n = self.rx.recv_into(self.buf)
            except BlockingIOError:
                break
            self._take(n, out)
        if len(out) > 1:
            self.lazy_ric += len(out) - 1
        return out

    def drain(self):
        """Read everything queued right now without waiting (e.g. reports that piled up while the muApp was not
        acting) and return the number of reports taken. RICtime moves to the newest."""
        out = []
        self.rx.setblocking(False)
        while True:
            try:
                n = self.rx.recv_into(self.buf)
            except BlockingIOError:
                break
            self._take(n, out)
        return len(out)

    def _take(self, n, out):
        if n != W.REPORT_SIZE:
            return
        self._take_report(bytes(self.buf[:n]), out)

    def _take_report(self, buf, out):
        rep = decode(buf)
        tti = int(rep["ran_tti"])
        if self.ric_time is not None:
            d = W.tti_diff(tti, self.ric_time)
            if d < -1000:
                self.restarts += 1  # gNB restarted: start over
            elif d <= 0:
                self.stale += 1
                return
            elif d > 1:
                self.lost += d - 1
        self.ric_time = tti
        self.reports += 1
        out.append(rep)

    def target_tti(self, rep, lead=None):
        return W.next_dl_tti(int(rep["ran_tti"]), int(rep["dl_mask"]), self.lead if lead is None else lead)

    def send(self, rep, weights, flags=0, hold=0, lead=None):
        """Send an action computed from report `rep`. weights: {du_ue_index: int weight}. Returns (seq, target)."""
        target = self.target_tti(rep, lead)
        if target is None or not weights:
            return None, None
        self.seq = (self.seq + 1) & 0xFFFFFFFF
        msg = W.encode_action(self.seq, target, int(rep["ran_tti"]), sorted(weights.items()), flags=flags,
                              hold=hold, t_src_report_ns=int(rep["t_report_ns"]))
        try:
            self.tx.sendto(msg, self.bridge_path)
            self.sent += 1
        except OSError:
            self.send_fail += 1
            return None, None
        return self.seq, target


# Slot service model of the E3Controller (RAN function 3): src/e3sm/sm_slot/e3sm_slot_wire.h there.
E3_RAN_FUNCTION = 3
E3_TELEMETRY_REPORT = 1  # rt_report: one jbpf_mac_sched_slot_report_info per slot
E3_TELEMETRY_OUTCOME = 2  # rt_outcome: one jbpf_mac_sched_slot_control_applied_info per actuation
E3_CONTROL_SLOT = 1  # one actuation (W.ACTUATION_SIZE bytes) for the gNB's slot mailbox
E3_HDR = struct.Struct("<HBBHH")  # magic, version, reserved, telemetry or control id, payload length
E3_MAGIC = 0x5E37
E3_VERSION = 1
# jbpf_mac_sched_slot_control_applied_info: slot_count, target_count, t_slot_ns, request_id, result, kind, cell_id, pad
OUTCOME = struct.Struct("<QQQIIHHI")
OUTCOME_NAMES = ("applied", "missed", "superseded", "expired", "invalid", "discarded")


class RtE3(RtE2):
    """The same client over E3AP: reports are indications of the E3Controller's slot service model and actions are
    its controls (libe3's Python binding, libe3py). poll(), drain() and send() behave as in RtE2.

    The gNB's verdict on each action (applied, missed, superseded, expired, invalid, discarded) arrives as a second
    telemetry stream when the controller loads the outcome codelet: take_outcomes() returns them, and
    outcome_counts counts them by result.

    An action goes out as the gNB's own actuation record behind the service model's 8-byte header. The controller
    checks the header and the size and the codelet copies the record, so its kind and target are this client's to
    set: send() sends DL weights for a RANtime, send_control() sends any payload under any control id.

    Environment: EDGERIC_E3_TRANSPORT ipc (default) | tcp, EDGERIC_E3_PORTS setup,publisher,subscriber (default
    9990,9991,9999, the ASN.1 convention): both as in the controller's e3: section.
    """

    def __init__(self, run_dir=None, lead=1, session=None, e3=None):
        """session and e3 replace libe3py's DAppSession and module, for tests without a controller."""
        if e3 is None:
            import libe3py as e3

        self.e3 = e3
        self.run_dir = run_dir or os.path.join(APP_DIR, "run")
        os.makedirs(self.run_dir, exist_ok=True)
        self.path = f"E3 RAN function {E3_RAN_FUNCTION}"
        self.lead = lead
        self.ric_time = None
        self.seq = 0
        self.reports = self.lazy_ric = self.lost = self.stale = self.restarts = self.sent = self.send_fail = 0
        self.outcomes = deque(maxlen=65536)
        self.outcome_counts = [0] * len(OUTCOME_NAMES)

        cfg = e3.E3Config()
        cfg.role = e3.E3Role_DAPP
        cfg.link_layer = e3.E3LinkLayer_ZMQ
        tcp = os.environ.get("EDGERIC_E3_TRANSPORT", "ipc") == "tcp"
        cfg.transport_layer = e3.E3TransportLayer_TCP if tcp else e3.E3TransportLayer_IPC
        cfg.encoding = e3.EncodingFormat_ASN1
        ports = [int(p) for p in os.environ.get("EDGERIC_E3_PORTS", "9990,9991,9999").split(",")]
        cfg.setup_port, cfg.publisher_port, cfg.subscriber_port = ports
        cfg.dapp_name = "edgeric_rt"
        self.s = session if session is not None else e3.DAppSession(cfg)
        if self.s.start() != 0:
            raise RuntimeError("E3: cannot start the dApp session")
        if self.s.wait_for_setup(5000) != 0:
            self.s.stop()
            raise RuntimeError("E3: no setup response; is the E3Controller running with the same transport?")
        telemetry = controls = None
        for i in range(self.s.setup_ran_function_count()):
            if self.s.setup_ran_function_id(i) == E3_RAN_FUNCTION:
                telemetry = [int(x) for x in self.s.setup_ran_function_telemetry(i)]
                controls = [int(x) for x in self.s.setup_ran_function_control(i)]
        if telemetry is None:
            self.s.stop()
            raise RuntimeError(f"E3: the controller does not offer RAN function {E3_RAN_FUNCTION} (slot_sm.enabled)")
        self.telemetry = telemetry
        self.controls = controls
        if self.s.subscribe(E3_RAN_FUNCTION, telemetry, controls, -1, -1) < 0:
            self.s.stop()
            raise RuntimeError("E3: subscribe failed")

    def close(self):
        try:
            self.s.unsubscribe(E3_RAN_FUNCTION)
            self.s.release()
        finally:
            self.s.stop()

    def _events(self, timeout_ms, out):
        evs = self.s.poll_events(256, timeout_ms)
        for ev in evs:
            if ev.kind != self.e3.E3_EVENT_INDICATION or ev.ran_function_id != E3_RAN_FUNCTION:
                continue
            buf = ev.get_payload()
            if len(buf) < E3_HDR.size:
                continue
            magic, _ver, _res, tel, length = E3_HDR.unpack_from(buf, 0)
            body = buf[E3_HDR.size:]
            if magic != E3_MAGIC or length != len(body):
                continue
            if tel == E3_TELEMETRY_REPORT and length == W.REPORT_SIZE:
                self._take_report(body, out)
            elif tel == E3_TELEMETRY_OUTCOME and length == OUTCOME.size:
                o = OUTCOME.unpack(body)
                self.outcomes.append(o)
                if o[4] < len(self.outcome_counts):
                    self.outcome_counts[o[4]] += 1
        return len(evs)

    def poll(self, timeout=1.0):
        out = []
        n = self._events(max(1, int(timeout * 1000)), out)
        while n == 256:
            n = self._events(0, out)
        if len(out) > 1:
            self.lazy_ric += len(out) - 1
        return out

    def drain(self):
        out = []
        while self._events(0, out) > 0:
            pass
        return len(out)

    def take_outcomes(self):
        """Outcomes received since the last call: (slot_count, target_count, t_slot_ns, request_id, result, kind,
        cell_id, pad) tuples, result indexing OUTCOME_NAMES."""
        out = list(self.outcomes)
        self.outcomes.clear()
        return out

    def send(self, rep, weights, flags=0, hold=0, lead=None):
        target = self.target_tti(rep, lead)
        if target is None or not weights:
            return None, None
        self.seq = (self.seq + 1) & 0xFFFFFFFF
        # No bridge stamps the send time on this path, so it is stamped here.
        msg = W.encode_actuation(self.seq, target, int(rep["ran_tti"]), sorted(weights.items()), flags=flags,
                                 hold=hold, t_src_report_ns=int(rep["t_report_ns"]), t_sent_ns=now_ns())
        if not self.send_control(E3_CONTROL_SLOT, msg):
            return None, None
        return self.seq, target

    def send_control(self, control_id, payload):
        """Send `payload` as a control of `control_id`: the header, then the bytes as the codelet of that control
        reads them. True when it left; the gNB's verdict on it comes back as an outcome."""
        hdr = E3_HDR.pack(E3_MAGIC, E3_VERSION, 0, control_id, len(payload))
        if self.s.send_control(E3_RAN_FUNCTION, control_id, hdr + bytes(payload)) < 0:
            self.send_fail += 1
            return False
        self.sent += 1
        return True


def connect(lead=1, transport=None):
    """The RT-E2 client for `transport`: "socket" (the jrtc bridge's Unix sockets) or "e3" (the E3Controller).
    Default: EDGERIC_RT_TRANSPORT, else "socket"."""
    transport = transport or os.environ.get("EDGERIC_RT_TRANSPORT", "socket")
    if transport == "e3":
        return RtE3(lead=lead)
    if transport == "socket":
        return RtE2(lead=lead)
    raise ValueError(f"unknown transport {transport!r}: socket or e3")


def to_int_weights(w, min_share=0.0, scale=1 << 16):
    """{ue: float >= 0} -> {ue: int}, shares below min_share dropped and the rest renormalized."""
    w = {u: float(x) for u, x in w.items() if x > 0 and np.isfinite(x)}
    tot = sum(w.values())
    if tot <= 0:
        return {}
    if min_share > 0:
        w = {u: x for u, x in w.items() if x / tot >= min_share}
        tot = sum(w.values())
        if tot <= 0:
            return {}
    return {u: max(1, int(round(scale * x / tot))) for u, x in w.items()}


class SampleRing:
    """Actions sent but not yet applied: seq -> sample. A sample completes when the report of its target TTI
    echoes the seq with status HIT; its reward comes from that report."""

    def __init__(self, maxlen=1024):
        self.pending = OrderedDict()
        self.maxlen = maxlen
        self.hit = 0
        self.expired = 0

    def add(self, seq, target, sample):
        self.pending[seq] = (target, sample)
        while len(self.pending) > self.maxlen:
            self.pending.popitem(last=False)
            self.expired += 1

    def resolve(self, rep):
        """If `rep` is the slot an action was applied in, pop and return (sample, rep); else None. Actions whose
        target is already past are dropped (they missed their TTI)."""
        tti = int(rep["ran_tti"])
        out = None
        if int(rep["act_status"]) == W.STATUS_HIT:
            item = self.pending.pop(int(rep["act_seq"]), None)
            if item is not None:
                self.hit += 1
                out = (item[1], rep)
        # Expire actions for slots already reported.
        while self.pending:
            seq, (target, _) = next(iter(self.pending.items()))
            if W.tti_diff(target, tti) <= 0:
                self.pending.popitem(last=False)
                self.expired += 1
            else:
                break
        return out


class Pacer:
    """Real-time placement of the muApp process."""

    @staticmethod
    def apply(cpus=None, fifo=0):
        msgs = []
        if cpus:
            try:
                os.sched_setaffinity(0, cpus)
                msgs.append(f"pinned to {sorted(cpus)}")
            except OSError as e:
                msgs.append(f"cannot pin: {e}")
        if fifo:
            try:
                os.sched_setscheduler(0, os.SCHED_FIFO, os.sched_param(fifo))
                msgs.append(f"SCHED_FIFO {fifo}")
            except OSError as e:
                msgs.append(f"cannot set SCHED_FIFO: {e}")
        return msgs


def parse_cpus(spec):
    out = set()
    for part in (spec or "").split(","):
        part = part.strip()
        if "-" in part:
            a, b = part.split("-", 1)
            out.update(range(int(a), int(b) + 1))
        elif part:
            out.add(int(part))
    return out


def now_ns():
    return time.monotonic_ns()
