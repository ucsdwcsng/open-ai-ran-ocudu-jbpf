#ifndef JBPF_SRSRAN_CONTEXTS_H
#define JBPF_SRSRAN_CONTEXTS_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <stdint.h>


#include "jbpf_helper_api_defs_ext.h"

typedef enum {
    JBPF_PROG_TYPE_RAN_OFH = CUSTOM_PROGRAM_START_ID,
    JBPF_PROG_TYPE_RAN_LAYER2,
    JBPF_PROG_TYPE_RAN_MAC_SCHED,
    JBPF_PROG_TYPE_RAN_GENERIC    
} jbpf_srsran_index_e;

typedef uint8_t JbpfDirection_t;
#define JBPF_DL (0)
#define JBPF_UL (1)

/* OFH context*/
struct jbpf_ran_ofh_ctx {
  uint64_t data; /* Pointer to beginning of buffer with int16_t IQ samples */
  uint64_t data_end; /* Pointer to end+1 of packet */
  uint64_t meta_data; /* Used by ebpf */
  /* Combination of frame, slot and cell_id, provide a unique
     context for an execution pipeline */
  uint16_t ctx_id; /* Context id (could be implementation specific) */
  JbpfDirection_t direction; /* 0 DL, 1 UL */
};

/* OFH U-plane (post-decode, decompressed) context.
 * Fired by the gNB right after uplane_decoder->decode() succeeds, so the
 * IQ samples are already decompressed (cbf16_t = bf16 real + bf16 imag,
 * 4 bytes/sample) and the slot/symbol metadata is already parsed. */
struct jbpf_ran_uplane_ctx {
  uint64_t data;       /* Pointer to cbf16_t IQ samples */
  uint64_t data_end;   /* Pointer to end+1 of IQ buffer */
  uint64_t meta_data;  /* Used by ebpf */
  uint16_t ctx_id;
  uint16_t sfn;        /* 3GPP system frame number */
  uint16_t subframe_id;
  uint16_t slot_id;    /* slot index within radio frame */
  uint16_t symbol_id;
  uint16_t start_prb;
  uint16_t nof_prbs;
  uint16_t eaxc;
  JbpfDirection_t direction; /* 0 DL, 1 UL */
};

/* Upper-PHY per-slot snapshot context.
 * Fired once per UL slot, on the last symbol, after the upper-PHY symbol
 * handler has populated the resource grid with the full slot. The IQ
 * samples are cbf16_t (already decompressed) and laid out contiguously
 * as [port][symbol][subcarrier] in the snapshot buffer the hook hands
 * the codelet. The codelet does not walk eCPRI/Open Fronthaul headers
 * nor does it accumulate per-symbol/per-section state. */
struct jbpf_ran_slot_ctx {
  uint64_t data;             /* Pointer to cbf16_t IQ snapshot */
  uint64_t data_end;         /* Pointer to end+1 of snapshot buffer */
  uint64_t meta_data;        /* Used by ebpf */
  /* CLOCK_MONOTONIC ns stamped by the gNB at hook fire (right before
   * the slot is handed off to the codelet). Anchor for RAN -> dApp
   * end-to-end latency measurement. Same clock as jbpf_time_get_ns()
   * once jbpf_patches/jbpf_monotonic_time.patch is applied (see
   * external/jbpf/src/core/jbpf_helper_impl.c). */
  uint64_t gnb_ts_ns;
  uint16_t ctx_id;           /* Sector id */
  uint16_t sfn;              /* 3GPP system frame number */
  uint16_t subframe_id;
  uint16_t slot_id;          /* slot index within subframe */
  uint16_t nof_ports;        /* number of antenna ports in the snapshot */
  uint16_t nof_symbols;      /* number of OFDM symbols in the slot (12 or 14) */
  uint16_t nof_subcarriers;  /* number of subcarriers per symbol (12 * nof_prbs) */
  /* Bit s set = symbol s of this slot is uplink per the TDD pattern; DL and
   * guard symbols of a mixed slot are 0. All nof_symbols bits set on FDD. */
  uint16_t valid_symbol_mask;
  /* Receptions the PHY expects in this slot: UEs with PUSCH, PUCCH
   * receptions (one per UE) and SRS receptions. All three 0 = no UE
   * transmits in the slot. Saturated at 254; JBPF_SLOT_COUNT_UNKNOWN in all
   * three when the PHY does not hold the slot's requests. */
  uint8_t n_ue;
  uint8_t n_pucch;
  uint8_t n_srs_ue;
  JbpfDirection_t direction; /* 0 DL, 1 UL */
};

#define JBPF_SLOT_COUNT_UNKNOWN (0xFF)

/* L2 context*/
struct jbpf_ran_layer2_ctx {
    uint64_t data; /* Pointer to beginning of variable-sized L2 struct */
    uint64_t data_end; /* Pointer to end+1 of variable-sized struct */
    uint64_t meta_data; /* Used for the program to store metadata */
    uint16_t ctx_id; 
    uint16_t frame; /* 3GPP frame number */
    uint16_t slot; /* 3GPP slot number */
    uint16_t cell_id; /* Cell id */
};


/* DU UE context */
struct jbpf_du_ue_ctx_info {
    uint16_t ctx_id;   /* Context id (could be implementation specific) */
    uint32_t du_ue_index;
    uint32_t tac;
    uint32_t plmn;
    uint64_t nci;
    uint16_t pci;
    uint16_t crnti;
};


/* MAC HARQ context */

typedef uint8_t JbpHarqEvent_t;
#define JBPF_HARQ_EVENT_TX (0)
#define JBPF_HARQ_EVENT_RETX (1)
#define JBPF_HARQ_EVENT_FAILURE (2)
#define JBPF_HARQ_EVENT_NUM (3)

struct jbpf_mac_sched_harq_ctx_info {
    JbpHarqEvent_t  harq_type; /* 0=TX, 1=RETX, 2=HARQ_FAILURE */
    uint8_t         harq_id;
    bool            ndi;
    uint8_t         nof_retxs;
    uint8_t         max_nof_harq_retxs;
    uint8_t         mcs_table;
    uint8_t         mcs;
    uint32_t        tbs_bytes;
    bool            slice_id_present;
    uint8_t         slice_id; 
};

struct jbpf_mac_sched_harq_ctx_info_dl {
    struct jbpf_mac_sched_harq_ctx_info h;
    uint8_t                             cqi;
};


/* MAC Scheduler context */
struct jbpf_mac_sched_ctx {
    uint64_t data; /* Pointer to beginning of variable-sized L2 struct */
    uint64_t data_end; /* Pointer to end+1 of variable-sized struct */
    uint64_t meta_data; /* Used by ebpf */
    uint64_t srs_meta_data1; /* Used for the program to store metadata */
    uint16_t ctx_id; /* Context id (could be implementation specific) */
    uint16_t du_ue_index; /* UE index */
    uint16_t cell_id; /* Cell id */
    uint16_t rnti; /* UE RNTI */
};


/* MAC scheduler DL control (EdgeRIC-style Max-Weight via PRB-share).
 * Fires per-UE per-slot at the DL grant point (scheduler_time_rr::alloc_dl_ue_newtx),
 * which is scheduler-policy-agnostic and works under the round-robin scheduler
 * (the PF scheduler in this fork collapses with >=2 UEs). srsRAN fills the
 * telemetry (rnti..cur_max_rbs) and passes a pointer to this struct as ctx.data;
 * a control codelet may WRITE new_max_rbs (+ set new_rbs_valid) to OVERRIDE the
 * per-UE maximum RB allocation for this slot -- i.e. the muApp turns a per-UE
 * weight into a share of the cell's PRBs (EdgeRIC's weight->PRB mechanism).
 * All fields are plain integers so the eBPF codelet needs no floating point. */
struct jbpf_mac_sched_dl_ctrl_info {
    uint16_t rnti;             /* srsRAN -> codelet */
    uint16_t du_ue_index;      /* srsRAN -> codelet */
    uint32_t tti;              /* srsRAN -> codelet: RANtime slot counter */
    uint32_t cqi;              /* srsRAN -> codelet: wideband CQI */
    uint32_t dl_backlog_bytes; /* srsRAN -> codelet: pending DL newTx bytes (backlog) */
    uint32_t cur_max_rbs;      /* srsRAN -> codelet: fair per-UE RB cap this slot (reference) */
    uint32_t new_rbs_valid;    /* codelet -> srsRAN: nonzero = apply new_max_rbs */
    uint32_t new_max_rbs;      /* codelet -> srsRAN: per-UE RB-share cap (weight->PRBs) */
};

/* CONTROL context for the mac_sched_dl_mcs_ctrl hook: per-UE DL MCS override at
 * the PDSCH MCS-selection (link-adaptation) point. All integers (no FP). */
struct jbpf_mac_sched_dl_mcs_ctrl_info {
    uint16_t rnti;             /* srsRAN -> codelet */
    uint16_t du_ue_index;      /* srsRAN -> codelet */
    uint32_t tti;              /* srsRAN -> codelet: RANtime slot counter */
    uint32_t cqi;              /* srsRAN -> codelet: wideband CQI */
    uint32_t mcs_table;        /* srsRAN -> codelet: PDSCH MCS table (0 qam64, 1 qam256, 2 qam64LowSe) */
    uint32_t cur_mcs;          /* srsRAN -> codelet: link-adaptation chosen DL MCS (reference) */
    uint32_t new_mcs_valid;    /* codelet -> srsRAN: nonzero = apply new_mcs */
    uint32_t new_mcs;          /* codelet -> srsRAN: per-UE DL MCS override (0..31) */
};

/* EdgeRIC-RT: per-TTI synchronized DL scheduling loop (paper: EdgeRIC, NSDI'24, RT-E2).
 * Every slot the gNB reports per-UE state tagged with RANtime (mac_sched_slot_report) and, before
 * DL scheduling, asks a control codelet for the muApp action tagged with this exact RANtime
 * (mac_sched_slot_ctrl). An action is applied only in the TTI it was computed for; any other slot
 * runs the stock scheduler. All fields are integers (eBPF has no floating point). */
#define JBPF_RT_MAX_UES (16)

/* Slot status of mac_sched_slot_ctrl (codelet -> srsRAN). */
#define JBPF_RT_STATUS_NONE (0) /* no action for this TTI: stock scheduler */
#define JBPF_RT_STATUS_HIT  (1) /* action tagged with this exact RANtime */
#define JBPF_RT_STATUS_HOLD (2) /* last HIT re-applied within the action's hold budget */

/* Action flags (act_flags). */
#define JBPF_RT_FLAG_WORK_CONSERVING (0x1u) /* hand RBs a UE cannot use to the next UE */
#define JBPF_RT_FLAG_GREEDY_PDCCH    (0x2u) /* let DL use the whole PDCCH budget */

/* Per-UE flags of the slot report (jbpf_rt_ue_report.flags). */
#define JBPF_RT_UE_FALLBACK  (0x01u) /* UE in fallback mode (not slice-scheduled) */
#define JBPF_RT_UE_CANDIDATE (0x02u) /* UE was a DL newTx candidate this slot */
#define JBPF_RT_UE_SELECTED  (0x04u) /* UE got a DL newTx grant on the EdgeRIC path */
#define JBPF_RT_UE_PDCCH_FAIL (0x08u) /* PDCCH allocation failed on the EdgeRIC path */
#define JBPF_RT_UE_UCI_FAIL  (0x10u) /* UCI (HARQ-ACK) allocation failed on the EdgeRIC path */
#define JBPF_RT_UE_IN_ACTION (0x20u) /* UE had a nonzero weight in the applied action */
#define JBPF_RT_UE_NO_QUOTA  (0x40u) /* UE's weight share rounded to 0 RBs */
#define JBPF_RT_UE_OVER_PDCCH (0x80u) /* UE not tried: DL PDCCH budget exhausted */

/* Per-UE entry of an EdgeRIC-RT action (muApp -> codelet -> srsRAN). 8 bytes. */
struct jbpf_rt_ue_action {
    uint32_t weight;      /* scheduling weight, any positive scale; 0 = do not schedule */
    uint16_t du_ue_index; /* DU UE index the weight is for */
    uint8_t  flags;       /* reserved */
    uint8_t  reserved;
};

/* EdgeRIC-RT on the slot-mailbox model (v2). Instead of deciding HIT/HOLD itself, a control codelet may hand
 * the gNB up to JBPF_RT_MAX_SUBMIT actuations per slot (submit[] of jbpf_mac_sched_slot_ctrl_info): typed records
 * with a target slot and a validity, which the gNB queues by target, applies at the start of exactly their target
 * slot, keeps in force for their validity unless superseded, and reports one outcome each
 * (mac_sched_slot_control_applied). The model and the names follow the slot mailbox of the WG2 slot control plane. */
#define JBPF_RT_MAX_SUBMIT (4)

/* api of jbpf_mac_sched_slot_ctrl_info: a v2 codelet sets it in every slot, with or without actuations. With it the
 * gNB ignores status and ue[] and runs its mailbox; without it (v1) the codelet decides HIT/HOLD itself, as before. */
#define JBPF_RT_API_MAILBOX (2)

/* Target of an actuation (jbpf_rt_actuation.target_kind). */
#define JBPF_RT_TARGET_NEXT  (0) /* the slot being decided */
#define JBPF_RT_TARGET_TTI   (1) /* the slot whose RANtime (low 32 bits of the slot count) is target */
#define JBPF_RT_TARGET_COUNT (2) /* that exact slot count */
#define JBPF_RT_TARGET_AFTER (3) /* target slots after the slot being decided */

/* Outcome of an actuation (jbpf_mac_sched_slot_control_applied_info.result). */
#define JBPF_RT_RESULT_APPLIED    (0) /* applied at the start of its target slot */
#define JBPF_RT_RESULT_MISSED     (1) /* its target slot passed first */
#define JBPF_RT_RESULT_SUPERSEDED (2) /* replaced by a later actuation */
#define JBPF_RT_RESULT_EXPIRED    (3) /* its validity ended: stock scheduler again */
#define JBPF_RT_RESULT_INVALID    (4) /* malformed */
#define JBPF_RT_RESULT_DISCARDED  (5) /* too far ahead, or the mailbox is full */

/* Kind of an actuation. */
#define JBPF_RT_KIND_DL_UE_WEIGHTS (0) /* per-UE DL weights: the EdgeRIC-RT PRB split */

/* One actuation, codelet -> srsRAN. 176 bytes. */
struct jbpf_rt_actuation {
    uint64_t target;            /* see target_kind */
    uint64_t t_src_report_ns;   /* echo of the source report time */
    uint64_t t_sent_ns;         /* echo of the bridge send time */
    uint32_t request_id;        /* the muApp's seq */
    uint32_t validity_slots;    /* slots in force from the target slot unless superseded; 0 = 1 */
    uint32_t src_tti;           /* RANtime of the report it was computed from */
    uint32_t flags;             /* JBPF_RT_FLAG_* */
    uint16_t target_kind;       /* JBPF_RT_TARGET_* */
    uint16_t n;                 /* valid entries in ue[] */
    uint32_t kind;              /* JBPF_RT_KIND_* */
    struct jbpf_rt_ue_action ue[JBPF_RT_MAX_UES];
};

/* CONTROL context for mac_sched_slot_ctrl: once per cell per slot, before DL scheduling. The first 208 bytes are
 * the v1 context, unchanged; the v2 fields follow. 928 bytes. */
struct jbpf_mac_sched_slot_ctrl_info {
    uint64_t t_slot_ns;           /* srsRAN -> codelet: CLOCK_MONOTONIC at slot start */
    uint32_t ran_tti;             /* srsRAN -> codelet: RANtime of this slot */
    uint16_t cell_id;             /* srsRAN -> codelet */
    uint8_t  is_dl;               /* srsRAN -> codelet: the slot carries DL */
    uint8_t  pad0;
    uint32_t status;              /* codelet -> srsRAN: JBPF_RT_STATUS_* */
    uint32_t act_seq;             /* codelet -> srsRAN: seq of the applied action */
    uint32_t act_tti;             /* codelet -> srsRAN: target RANtime of the applied action */
    uint32_t act_src_tti;         /* codelet -> srsRAN: RANtime of the report it was computed from */
    uint32_t act_flags;           /* codelet -> srsRAN: JBPF_RT_FLAG_* */
    uint32_t n;                   /* codelet -> srsRAN: valid entries in ue[] */
    uint64_t act_t_src_report_ns; /* codelet -> srsRAN: echo of the source report time */
    uint64_t act_t_sent_ns;       /* codelet -> srsRAN: echo of the bridge send time */
    uint32_t n_rx;                /* codelet -> srsRAN: cumulative actions received */
    uint32_t n_late;              /* codelet -> srsRAN: cumulative actions that arrived after their TTI */
    uint32_t n_early;             /* codelet -> srsRAN: cumulative actions too far ahead */
    uint32_t n_overwritten;       /* codelet -> srsRAN: cumulative actions replaced by a newer one */
    uint32_t n_bad;               /* codelet -> srsRAN: cumulative malformed actions */
    uint32_t n_hit;               /* codelet -> srsRAN: cumulative slots with a HIT */
    struct jbpf_rt_ue_action ue[JBPF_RT_MAX_UES];
    /* v2 (slot mailbox). */
    uint64_t slot_count;          /* srsRAN -> codelet: 64-bit RANtime of this slot, never wraps */
    uint32_t n_submit;            /* codelet -> srsRAN: valid entries in submit[] (api JBPF_RT_API_MAILBOX) */
    uint32_t api;                 /* codelet -> srsRAN: JBPF_RT_API_MAILBOX for v2; 0 (v1) otherwise */
    struct jbpf_rt_actuation submit[JBPF_RT_MAX_SUBMIT];
};

/* Outcome of one actuation (v2), srsRAN -> codelet, fired once per outcome by mac_sched_slot_control_applied: the
 * counterpart of the seam slot.control_applied of the WG2 slot control plane. 40 bytes. */
struct jbpf_mac_sched_slot_control_applied_info {
    uint64_t slot_count;          /* slot at which the scheduler acted (applied slot, or slot seen when missed) */
    uint64_t target_count;        /* the resolved target slot (0 when it could not be resolved) */
    uint64_t t_slot_ns;           /* CLOCK_MONOTONIC at the start of that slot */
    uint32_t request_id;
    uint32_t result;              /* JBPF_RT_RESULT_* */
    uint16_t kind;                /* JBPF_RT_KIND_* */
    uint16_t cell_id;
    uint32_t pad;
};

/* Per-UE entry of the EdgeRIC-RT slot report. Same layout as nanopb rt_ue (15 x uint32). */
struct jbpf_rt_ue_report {
    uint32_t du_ue_index;
    uint32_t rnti;
    uint32_t cqi;              /* last reported wideband CQI */
    uint32_t eff_cqi_x100;     /* CQI after the OLLA offset, x100 */
    uint32_t olla_mcs;         /* MCS link adaptation would pick now (qam64 table) */
    uint32_t dl_pending_bytes; /* DL backlog after this slot's grants */
    uint32_t free_harqs;       /* empty DL HARQ processes */
    uint32_t dl_prbs;          /* PRBs granted this slot (newTx + reTx) */
    uint32_t newtx_tbs;        /* TB bytes of new transmissions this slot */
    uint32_t retx_tbs;         /* TB bytes of retransmissions this slot */
    uint32_t dl_mcs;           /* MCS granted this slot (max over grants) */
    uint32_t drb_bytes;        /* DRB SDU bytes scheduled this slot (no padding, no CEs) */
    uint32_t rb_quota;         /* RB quota from the applied action (EdgeRIC path) */
    uint32_t weight;           /* weight from the applied action */
    uint32_t flags;            /* JBPF_RT_UE_* */
};

/* Context of mac_sched_slot_report: once per cell per slot, after the slot is scheduled.
 * Byte-identical to the nanopb struct of rt_report.proto (uint64 fields, uint32 fields,
 * pb_size_t ue_count, ue[16]), so the codelet can output it as is. 1080 bytes. */
struct jbpf_mac_sched_slot_report_info {
    uint64_t t_slot_ns;           /* CLOCK_MONOTONIC at slot start */
    uint64_t t_report_ns;         /* CLOCK_MONOTONIC when the report is emitted */
    uint64_t act_t_src_report_ns; /* echo of the applied action */
    uint64_t act_t_sent_ns;       /* echo of the applied action */
    uint32_t ran_tti;             /* RANtime of this slot */
    uint32_t sfn;
    uint32_t slot;
    uint32_t is_dl;
    uint32_t dl_mask;             /* bit k set if slot (ran_tti + k) carries DL */
    uint32_t dl_rbs_avail;        /* RBs available for DL newTx this slot (R_total) */
    uint32_t dl_rbs_used;         /* RBs granted to UE PDSCHs this slot */
    uint32_t n_weighted;          /* UEs with a nonzero weight in the applied action */
    uint32_t n_sel;               /* UEs granted on the EdgeRIC path */
    uint32_t act_status;          /* JBPF_RT_STATUS_* */
    uint32_t act_seq;
    uint32_t act_tti;
    uint32_t act_src_tti;
    uint32_t act_flags;
    uint32_t n_rx;
    uint32_t n_late;
    uint32_t n_early;
    uint32_t n_overwritten;
    uint32_t n_bad;
    uint32_t n_hit;
    uint32_t cell_id;
    uint16_t ue_count;            /* valid entries in ue[] (nanopb pb_size_t) */
    uint16_t pad0;
    struct jbpf_rt_ue_report ue[JBPF_RT_MAX_UES];
};


/* E1 context info */
struct jbpf_cucp_e1_ctx_info {
    uint16_t ctx_id;   /* Context id (could be implementation specific) */
    uint64_t cu_cp_ue_index; 
    uint64_t gnb_cu_cp_ue_e1ap_id; 
    uint64_t gnb_cu_up_ue_e1ap_id; 
};
struct jbpf_cuup_e1_ctx_info {
    uint16_t ctx_id;   /* Context id (could be implementation specific) */
    uint64_t cu_up_ue_index; 
    uint64_t gnb_cu_cp_ue_e1ap_id; 
    uint64_t gnb_cu_up_ue_e1ap_id; 
};

/* CUCP UE context info */
struct jbpf_cucp_uemgr_ctx_info {
    uint16_t ctx_id;    /* Context id (could be implementation specific) */
    uint16_t du_index;  
    uint32_t plmn;      /* (mcc << 16) || mnc */ 
    uint64_t cu_cp_ue_index; 
};

/* RRC context info */
struct jbpf_rrc_ctx_info {
    uint16_t ctx_id;    /* Context id (could be implementation specific) */
    uint64_t cu_cp_ue_index; 
};

typedef enum {
    RRC_SETUP = 1,
    RRC_RECONFIGURATION,
    RRC_REESTABLISHMENT,
    RRC_UE_CAPABILITY,
    RRC_PROCEDURE_MAX
} JbpfRrcProcedure_t;

/* RLC context info */

typedef enum {
    JBPF_RLC_MODE_TM = 1,
    JBPF_RLC_MODE_UM,
    JBPF_RLC_MODE_AM,
    JBPF_RLC_MODE_MAX
} JbpfRlcMode_t;

typedef enum {
    JBPF_RLC_PDUTYPE_STATUS = 1,
    JBPF_RLC_PDUTYPE_DATA,
    JBPF_RLC_PDUTYPE_DATA_RETX,
    JBPF_RLC_PDUTYPE_MAX
} JbpfRlcPdu_t;


typedef struct {
    uint8_t used;      /* Is the window used, 0 = not-used, 1 = used */
    uint32_t num_pkts;     /* Total packets */
    uint32_t num_bytes;    /* Total bytes*/
} jbpf_queue_info_t;

struct jbpf_rlc_ctx_info {
    uint16_t ctx_id;    /* Context id (could be implementation specific) */
    uint64_t gnb_du_id;
    uint16_t du_ue_index; 
    uint8_t is_srb;  /* true=srb, false=drb */
    uint8_t rb_id;   /* if is_srb=True:    0=srb0, 1=srb1, 2=srb2,
                     if is_srb=False:      1=drb1, 2=drb2, 3-drb3 ... */
    JbpfDirection_t direction; /* 0 DL, 1 UL */
    JbpfRlcMode_t rlc_mode;  /* 0=TM, 1=UM, 2=AM*/

    union {
        struct {
            jbpf_queue_info_t sdu_queue_info; /* SDU queue info */
        } tm_tx;
        struct {
            jbpf_queue_info_t sdu_queue_info; /* SDU queue info */
        } um_tx;
        struct {
            jbpf_queue_info_t sdu_queue_info; /* SDU queue info */
            jbpf_queue_info_t window_info;  /* Window info */
        } am_tx;
        struct {
            uint32_t window_num_pkts;  /* Window info */
        } um_rx;
        struct {
            uint32_t window_num_pkts;  /* Window info */
        } am_rx;
    } u;
};


/* PDCP context */
typedef enum {
    JBPF_PDCP_DL_SDU_DROP__EARLY = 1,
    JBPF_PDCP_DL_SDU_DROP__ENTITY_STOPPED,
    JBPF_PDCP_DL_SDU_DROP__MAXIMUM_COUNT,
    JBPF_PDCP_DL_SDU_DROP__INTERNAL_ERROR,
    JBPF_PDCP_DL_SDU_DROP__CIPH_INTEG_ERROR
} JbpfPdcpDlSduDrop_t;

typedef enum {
    JBPF_PDCP_UL_PDU_DROP__EMPTY_PDU = 1,
    JBPF_PDCP_UL_PDU_DROP__INTERNAL_ERROR,
    JBPF_PDCP_UL_PDU_DROP__MALFORMED,
    JBPF_PDCP_UL_PDU_DROP__MAXIMUM_COUNT
} JbpfPdcpUlPduDrop_t;

struct jbpf_pdcp_ctx_info {
    uint16_t ctx_id;   /* Context id (could be implementation specific) */
    uint32_t cu_ue_index;   /* if is_srb=True is cu_cp_ue_index, if is_srb=False is cu_up_ue_index */
    uint8_t is_srb; /* true=srb, false=drb */
    uint8_t rb_id;   /* if is_srb=True:    0=srb0, 1=srb1, 2=srb2,
                        if is_srb=False:   1=drb1, 2=drb2, 3-drb3 ... */
    uint8_t rlc_mode;  /* 0=UM, 1=AM*/

    // window details
    jbpf_queue_info_t window_info;  /* Window info */
};  

typedef enum {
    NGAP_PROCEDURE_INITIAL_CONTEXT_SETUP = 1,
    NGAP_PROCEDURE_UE_CONTEXT_RELEASE,
    NGAP_PROCEDURE_PDU_SESSION_SETUP,
    NGAP_PROCEDURE_PDU_SESSION_MODIFY,
    NGAP_PROCEDURE_PDU_SESSION_RELEASE,
    NGAP_PROCEDURE_RESOURCE_ALLOCATION,
    NGAP_PROCEDURE_MAX
} JbpfNgapProcedure_t;


/* NBAP context */

struct jbpf_ngap_ctx_info {
    uint16_t ctx_id;    /* Context id (could be implementation specific) */
    uint64_t cucp_ue_index; 
    uint16_t ran_ue_ngap_id_set;
    uint64_t ran_ue_ngap_id; /* RAN UE NGAP ID */
    uint16_t amf_ue_ngap_id_set;
    uint64_t amf_ue_ngap_id; /* AMF UE NGAP ID */
};

/* srsRAN generic context */
struct jbpf_ran_generic_ctx {
    uint64_t data; /* Pointer to beginning of buffer with int16_t IQ samples */
    uint64_t data_end; /* Pointer to end+1 of packet */
    uint64_t meta_data; /* Used by ebpf */
    uint64_t srs_meta_data1; /* Used for the program to store metadata */
    uint64_t srs_meta_data2; /* Used for the program to store metadata */
    uint64_t srs_meta_data3; /* Used for the program to store metadata */
    uint64_t srs_meta_data4; /* Used for the program to store metadata */
};

/* CONTROL context for the rlc_dl_ctrl hook (RLC AM DRBs only; not called for SRBs).
 * srsRAN fills the identity + cur_* limits and passes a pointer to this struct
 * as ctx.data; the control codelet may WRITE new_byte_limit / new_sdu_limit
 * through ctx.data, and srsRAN reads them back after the hook returns. 0 means
 * "no change"; other values are clamped by the gNB (byte limit to
 * [one max PDCP PDU, configured queue-bytes], SDU limit to [1, configured queue-size]).
 * This is the actuation path for dynamic RLC buffer management. */
struct jbpf_rlc_ctrl_info {
    uint16_t du_ue_index;
    uint8_t  is_srb;   /* always 0 (kept for layout compatibility) */
    uint8_t  rb_id;    /* DRB id */
    uint32_t cur_byte_limit;   /* srsRAN -> codelet: the queue's current byte limit */
    uint32_t new_byte_limit;   /* codelet -> srsRAN: desired byte limit (0 = leave unchanged) */
    uint32_t cur_sdu_limit;    /* srsRAN -> codelet: the queue's current SDU-count limit */
    uint32_t new_sdu_limit;    /* codelet -> srsRAN: desired SDU-count limit (0 = leave unchanged) */
    uint32_t cfg_byte_limit;   /* srsRAN -> codelet: CONFIGURED byte limit (queue-bytes); write it back to reset */
    uint32_t cfg_sdu_limit;    /* srsRAN -> codelet: CONFIGURED SDU limit (queue-size = queue capacity) */
};
  




#ifdef __cplusplus
}
#endif

#endif // JBPF_SRSRAN_CONTEXTS_H
