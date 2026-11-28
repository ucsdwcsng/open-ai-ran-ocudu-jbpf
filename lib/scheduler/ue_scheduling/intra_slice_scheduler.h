// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#pragma once

#include "../policy/scheduler_policy.h"
#include "../slicing/ran_slice_candidate.h"
#include "edgeric_rt.h"
#include "ue_cell_grid_allocator.h"

namespace ocudu {

class pdcch_resource_allocator;
class scheduler_policy;
class ue_repository;
class cell_metrics_handler;

class intra_slice_scheduler
{
public:
  intra_slice_scheduler(const scheduler_ue_expert_config& expert_cfg_,
                        ue_repository&                    ues,
                        ue_cell_repository&               cell_ues,
                        pdcch_resource_allocator&         pdcch_alloc,
                        uci_allocator&                    uci_alloc,
                        srs_allocator&                    srs_alloc_,
                        cell_resource_allocator&          cell_alloc,
                        cell_metrics_handler&             cell_metrics_,
                        ocudulog::basic_logger&           logger_);

  /// Reset context in preparation for new slot.
  void slot_indication(slot_point sl_tx);

  /// Called once all the UE grants have been allocated for a slot and cell.
  void post_process_results();

  /// Schedule DL grants for a given slice candidate.
  void dl_sched(dl_ran_slice_candidate slice, scheduler_policy& dl_policy);

  /// Schedule UL grants for a given slice candidate.
  void ul_sched(ul_ran_slice_candidate slice, scheduler_policy& ul_policy);

  /// EdgeRIC-RT: replaces the action of the current slot. Call after slot_indication(); used by tests, since in the
  /// gNB the action comes from the mac_sched_slot_ctrl codelet.
  void set_rt_action(const edgeric_rt::slot_action& act) { rt_act = act; }

  /// EdgeRIC-RT: RANtime of the current slot (counts every slot, including skipped ones).
  uint32_t rt_ran_tti() const { return rt_tti; }

  /// EdgeRIC-RT outcome of one UE on the EdgeRIC path of the current slot.
  struct rt_ue_outcome {
    du_ue_index_t ue_index;
    uint32_t      weight;
    uint32_t      quota;
    uint32_t      got;
    uint32_t      flags;
  };

  /// EdgeRIC-RT: per-UE outcome of the current slot (empty unless the EdgeRIC path ran).
  span<const rt_ue_outcome> rt_outcome() const { return rt_out; }

private:
  /// Context for a given slice scheduling.
  struct slice_ue_group_scheduler {
    slice_ue_group_scheduler(intra_slice_scheduler& parent_) : parent(&parent_) {}

    /// Generate a group of UE candidates for DL scheduling in a round-robin fashion.
    void fill_ue_dl_candidate_group(std::vector<ue_newtx_candidate>& candidates, const dl_ran_slice_candidate& slice);

    /// Generate a group of UE candidates for UL scheduling in a round-robin fashion.
    void fill_ue_ul_candidate_group(std::vector<ue_newtx_candidate>& candidates, const ul_ran_slice_candidate& slice);

  private:
    void fill_ue_candidate_group(std::vector<ue_newtx_candidate>& candidates,
                                 bool                             is_dl,
                                 const slice_ue_repository&       slice_ues);

    intra_slice_scheduler* parent;

    /// Offset to the start UE index of the next UE group to be scheduled. It will be updated every SFN based on
    /// on the \c last_dl_count and \c last_ul_count.
    unsigned group_offset = 0;
    /// Last PDCCH slot at which this slice was scheduled.
    slot_point last_pdcch_tx;
    /// Number of UEs evaluated during the DL candidate group selection for the last frame.
    unsigned max_dl_ue_count = 0;
    /// Number of UEs evaluated during the UL candidate group selection for the last frame.
    unsigned max_ul_ue_count = 0;
  };

  /// Determines whether a UE can be DL scheduled in a given slot.
  bool can_allocate_pdsch(const slice_ue& u, const ue_cell& ue_cc) const;

  /// Determines whether a UE can be UL scheduled in a given slot.
  bool can_allocate_pusch(const slice_ue& u, const ue_cell& ue_cc) const;

  std::optional<ue_newtx_candidate> create_newtx_dl_candidate(const slice_ue& u) const;

  std::optional<ue_newtx_candidate> create_newtx_ul_candidate(const slice_ue& u) const;

  void prepare_newtx_dl_candidates(const dl_ran_slice_candidate& slice, scheduler_policy& dl_policy);

  void prepare_newtx_ul_candidates(const ul_ran_slice_candidate& slice, scheduler_policy& ul_policy);

  unsigned schedule_dl_retx_candidates(dl_ran_slice_candidate& slice, unsigned max_ue_grants_to_alloc);

  unsigned schedule_ul_retx_candidates(ul_ran_slice_candidate& slice, unsigned max_ue_grants_to_alloc);

  unsigned schedule_dl_newtx_candidates(dl_ran_slice_candidate& slice,
                                        scheduler_policy&       dl_policy,
                                        unsigned                max_ue_grants_to_alloc);

  unsigned schedule_ul_newtx_candidates(ul_ran_slice_candidate& slice,
                                        scheduler_policy&       ul_policy,
                                        unsigned                max_ue_grants_to_alloc);

  /// EdgeRIC-RT DL newTx path: splits the slot's RBs among the UEs of the applied action in proportion to their
  /// weights, instead of the policy priorities.
  unsigned schedule_dl_newtx_edgeric(dl_ran_slice_candidate& slice,
                                     scheduler_policy&       dl_policy,
                                     unsigned                max_ue_grants_to_alloc);

  /// Derives VRBs/CRBs for a pending DL newTx grant capped at \c max_grant_size RBs and commits it to the grid.
  /// Returns the number of RBs allocated, or nullopt if no VRBs could be found (the grant is then left empty).
  std::optional<unsigned> commit_dl_newtx_grant(dl_ran_slice_candidate&                         slice,
                                                ue_cell_grid_allocator::dl_newtx_grant_builder& grant_builder,
                                                unsigned                                        max_grant_size);

  /// EdgeRIC-RT: runs the mac_sched_slot_ctrl hook and stores the action of this slot.
  void rt_run_ctrl_hook();

  /// EdgeRIC-RT: fills and emits the per-slot report through the mac_sched_slot_report hook.
  void rt_publish_report();

  unsigned max_pdschs_to_alloc(const dl_ran_slice_candidate& slice) const;

  unsigned max_puschs_to_alloc(const ul_ran_slice_candidate& slice) const;

  // Called when bitmap of used VRBs needs to be recalculated.
  void update_used_dl_vrbs(const dl_ran_slice_candidate& slice);
  void update_used_ul_vrbs(const ul_ran_slice_candidate& slice);

  const scheduler_ue_expert_config& expert_cfg;
  const cell_resource_allocator&    cell_alloc;
  cell_metrics_handler&             cell_metrics;
  cell_harq_manager&                cell_harqs;
  uci_allocator&                    uci_alloc;
  srs_allocator&                    srs_alloc;
  ue_repository&                    ues;
  ocudulog::basic_logger&           logger;

  // Derived parameters.
  const unsigned expected_pdschs_per_slot;

  /// Handler of grid allocations.
  ue_cell_grid_allocator ue_alloc;

  // Slot at which PDCCH is scheduled.
  slot_point pdcch_slot;

  // Number of allocation attempts for DL in the given slot.
  unsigned dl_attempts_count = 0;
  unsigned ul_attempts_count = 0;

  // Information related with the scheduling of each slice that needs to be stored and retrieved across different slots.
  slotted_id_vector<ran_slice_id_t, slice_ue_group_scheduler> slice_ctxt_list;

  // UE candidates for on-going scheduling.
  std::vector<ue_newtx_candidate> newtx_candidates;

  slot_point pdsch_slot;
  slot_point pusch_slot;
  vrb_bitmap used_dl_vrbs;
  bool       enable_pdsch_interleaving = false;
  vrb_bitmap used_ul_vrbs;
  // Minimum symbol index used for SRS resources within this slot.
  unsigned min_srs_symbol = 0;

  // Grants being built for the current slice.
  std::vector<ue_cell_grid_allocator::dl_newtx_grant_builder> pending_dl_newtxs;
  std::vector<ue_cell_grid_allocator::ul_newtx_grant_builder> pending_ul_newtxs;

  // EdgeRIC-RT state of the current slot.
  /// RANtime: advanced by the number of slots elapsed, so skipped slots count.
  uint32_t   rt_tti = 0;
  slot_point rt_last_sl;
#ifdef JBPF_ENABLED
  /// CLOCK_MONOTONIC at slot start, in ns (0 when no EdgeRIC-RT codelet is loaded).
  uint64_t rt_t_slot_ns = 0;
#endif
  /// Action applied to this slot.
  edgeric_rt::slot_action rt_act;
  /// Whether the EdgeRIC path already ran in this slot.
  bool rt_dl_done = false;
  /// RBs available to DL newTx in this slot (R_total), and UEs weighted / selected on the EdgeRIC path.
  unsigned rt_rbs_avail  = 0;
  unsigned rt_n_weighted = 0;
  unsigned rt_n_sel      = 0;
#ifdef JBPF_ENABLED
  /// Cumulative codelet counters, as last reported by the control codelet (v1) or kept by the mailbox (v2).
  std::array<uint32_t, 6> rt_counters = {};
  /// 64-bit RANtime: advanced with rt_tti, which is its low 32 bits; never wraps.
  uint64_t rt_slot_count = 0;
  /// EdgeRIC-RT v2: the slot mailbox of the cell, and whether the control codelet uses it.
  edgeric_rt::slot_mailbox rt_mbx;
  bool                     rt_v2 = false;
  /// Ends the v2 mode (codelet unloaded or back to v1): what is pending or in force ends as discarded.
  void rt_leave_v2();
  /// Hands the mailbox's outcomes of this slot to mac_sched_slot_control_applied, then drops them.
  void rt_emit_outcomes();
#endif
  static_vector<rt_ue_outcome, edgeric_rt::max_ues> rt_out;
};

} // namespace ocudu
