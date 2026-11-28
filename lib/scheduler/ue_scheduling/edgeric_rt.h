// EdgeRIC-RT: per-TTI synchronized DL scheduling (EdgeRIC, NSDI'24).
//
// A muApp sends, for one exact RANtime, a weight per UE. On that TTI the intra-slice scheduler gives UE i
// R_i = w_i / sum(w) * R_total RBs (largest-remainder rounding). On every other TTI the stock policy runs.

#pragma once

#include "ocudu/adt/span.h"
#include "ocudu/adt/static_vector.h"
#include "ocudu/ran/du_types.h"
#include "ocudu/support/ocudu_assert.h"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

namespace ocudu {
namespace edgeric_rt {

/// Maximum number of UEs in one action (JBPF_RT_MAX_UES).
constexpr unsigned max_ues = 16;

/// Slot status of the action (mirrors JBPF_RT_STATUS_*).
enum class slot_status : uint8_t { none = 0, hit = 1, hold = 2 };

/// Action flags (mirror JBPF_RT_FLAG_*).
constexpr uint32_t flag_work_conserving = 0x1U;
constexpr uint32_t flag_greedy_pdcch    = 0x2U;

/// Per-UE outcome flags of the slot report (mirror JBPF_RT_UE_*).
constexpr uint32_t ue_flag_fallback   = 0x01U; ///< UE in fallback mode (not slice-scheduled).
constexpr uint32_t ue_flag_candidate  = 0x02U; ///< DL newTx candidate in this slot.
constexpr uint32_t ue_flag_selected   = 0x04U; ///< Granted on the EdgeRIC path.
constexpr uint32_t ue_flag_pdcch_fail = 0x08U; ///< PDCCH allocation failed on the EdgeRIC path.
constexpr uint32_t ue_flag_uci_fail   = 0x10U; ///< UCI (HARQ-ACK) allocation failed on the EdgeRIC path.
constexpr uint32_t ue_flag_in_action  = 0x20U; ///< Nonzero weight in the applied action.
constexpr uint32_t ue_flag_no_quota   = 0x40U; ///< Weight share rounded to zero RBs.
constexpr uint32_t ue_flag_over_pdcch = 0x80U; ///< Not tried: DL PDCCH budget exhausted.

/// Weight of one UE in an action.
struct ue_weight {
  du_ue_index_t ue_index;
  uint32_t      weight;
};

/// Action applied to the current slot.
struct slot_action {
  slot_status                         status = slot_status::none;
  uint32_t                            seq     = 0;
  uint32_t                            tti     = 0;
  uint32_t                            src_tti = 0;
  uint32_t                            flags   = 0;
  uint64_t                            t_src_report_ns = 0;
  uint64_t                            t_sent_ns       = 0;
  static_vector<ue_weight, max_ues>   ues;

  bool active() const { return status != slot_status::none and not ues.empty(); }
  bool work_conserving() const { return (flags & flag_work_conserving) != 0; }
  bool greedy_pdcch() const { return (flags & flag_greedy_pdcch) != 0; }

  uint32_t weight_of(du_ue_index_t ue_index) const
  {
    for (const auto& e : ues) {
      if (e.ue_index == ue_index) {
        return e.weight;
      }
    }
    return 0;
  }
};

/// \brief Largest-remainder apportionment of \c total units in proportion to \c weights.
///
/// The quotas sum to \c total whenever some weight is nonzero; a zero weight always gets zero. Ties in the remainder go
/// to the lower position, so the result is deterministic.
inline void lr_apportion(span<const uint64_t> weights, unsigned total, span<unsigned> quotas)
{
  ocudu_assert(weights.size() == quotas.size(), "lr_apportion: size mismatch");
  ocudu_assert(weights.size() <= max_ues, "lr_apportion: too many entries");
  std::fill(quotas.begin(), quotas.end(), 0U);

  uint64_t sum = 0;
  for (uint64_t w : weights) {
    sum += w;
  }
  if (sum == 0 or total == 0) {
    return;
  }

  // Integer parts; weights are at most 2^32 and total at most a few hundred RBs, so w * total fits in 64 bits.
  static_vector<std::pair<uint64_t, unsigned>, max_ues> remainders;
  unsigned                                              assigned = 0;
  for (unsigned i = 0, e = weights.size(); i != e; ++i) {
    const uint64_t num = weights[i] * total;
    quotas[i]          = static_cast<unsigned>(num / sum);
    assigned += quotas[i];
    remainders.emplace_back(num % sum, i);
  }

  // Hand the units still unassigned to the largest remainders. Fewer units are left than there are entries with a
  // nonzero remainder, so zero weights never receive any.
  std::stable_sort(remainders.begin(), remainders.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  for (unsigned k = 0; assigned < total and k != remainders.size(); ++k, ++assigned) {
    ++quotas[remainders[k].second];
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// Slot mailbox (EdgeRIC-RT on the slot-mailbox model of the WG2 slot control plane, docs/dapp/slot_timing.md of
// ocudu-dapp-platform).
//
// An actuation is a typed control record with a target slot and a validity. The control codelet submits it at the start
// of a slot; the scheduler applies it at the start of the decision of exactly its target slot, keeps it in force for
// validity_slots slots unless a later one supersedes it, and reports one outcome per request. Slots are counted with a
// 64-bit slot count that never wraps and advances by the slots elapsed, so a skipped slot still counts (RANtime is its
// low 32 bits). The names follow the slot control plane, so that this mailbox can give way to slot_mailbox and
// slot_actor once those are in the tree: dl_ue_weights then becomes one more slot_actuation_kind.
//
// Everything runs on the scheduler thread of the cell, without allocation or lock.
// ---------------------------------------------------------------------------------------------------------------------

/// How the target slot of an actuation is given (mirrors JBPF_RT_TARGET_*; cf. ocudu::slot_target).
enum class target_kind : uint8_t {
  next     = 0, ///< The slot being decided when the actuation is submitted. Never missed.
  at_tti   = 1, ///< The slot whose RANtime (low 32 bits of the slot count) is the value; the nearest one from now.
  at_count = 2, ///< That exact slot count.
  after    = 3, ///< value slots after the slot being decided (value >= 1).
};

/// Outcome of an actuation (mirrors JBPF_RT_RESULT_*; cf. ocudu::slot_actuation_outcome).
enum class actuation_result : uint8_t {
  applied            = 0, ///< Applied at the start of its target slot.
  target_slot_missed = 1, ///< Its target slot passed before it could be applied (late, or a skipped slot).
  superseded         = 2, ///< Replaced by a later actuation, pending for the same slot or applied while it was in force.
  expired            = 3, ///< Its validity ended: the stock scheduler runs again.
  invalid            = 4, ///< Rejected at submission: malformed (no UE with a nonzero weight, unknown target kind).
  discarded          = 5, ///< Rejected at submission: too far ahead, or the mailbox is full.
};

/// Kind of an actuation. EdgeRIC-RT has one; the slot control plane has more (slice allocation, quiet window, ...).
enum class actuation_kind : uint8_t { dl_ue_weights = 0 };

/// A typed control record with a target slot (cf. ocudu::slot_actuation).
struct actuation {
  uint32_t       request_id = 0;
  actuation_kind kind       = actuation_kind::dl_ue_weights;
  target_kind    target     = target_kind::next;
  uint64_t       target_value = 0;
  /// Slots the actuation stays in force from its target slot, unless superseded. Zero counts as one.
  uint32_t validity_slots = 1;
  /// Weights and flags of the dl_ue_weights kind, and the echo fields of the muApp.
  slot_action action;
};

/// Outcome of one request (cf. ocudu::slot_actuation_outcome).
struct actuation_outcome {
  uint32_t         request_id = 0;
  actuation_result result     = actuation_result::applied;
  actuation_kind   kind       = actuation_kind::dl_ue_weights;
  /// Slot at which the scheduler acted: the applied slot, or the slot seen when the target was missed.
  uint64_t slot_count = 0;
  /// The resolved target slot (zero when it could not be resolved).
  uint64_t target_count = 0;
};

/// Cumulative counters of a mailbox; the same six as the EdgeRIC-RT control codelet reports.
struct mailbox_counters {
  uint32_t n_rx          = 0; ///< Actuations submitted.
  uint32_t n_late        = 0; ///< target_slot_missed.
  uint32_t n_early       = 0; ///< discarded.
  uint32_t n_overwritten = 0; ///< superseded.
  uint32_t n_bad         = 0; ///< invalid.
  uint32_t n_hit         = 0; ///< applied.
};

/// \brief Per-cell slot mailbox of EdgeRIC-RT.
///
/// Usage, once per slot on the scheduler thread: begin_slot(now), then submit() what the control codelet hands in, then
/// on_slot(), which applies what is due and returns the actuation in force in this slot.
class slot_mailbox
{
public:
  /// Actuations that may wait for their slot.
  static constexpr unsigned max_pending = 64;
  /// Largest distance between the slot being decided and a target (about half a second at 30 kHz).
  static constexpr uint64_t max_lead_slots = 1024;
  /// Outcomes kept between two drains.
  static constexpr unsigned max_outcomes = 64;

  /// Starts the slot with slot count \c now.
  void begin_slot(uint64_t now_) { now = now_; }

  /// Queues \c a for its target slot, or rejects it at once with an outcome. Returns true when queued.
  bool submit(const actuation& a)
  {
    ++counters.n_rx;
    if (a.action.ues.empty() or
        std::none_of(a.action.ues.begin(), a.action.ues.end(), [](const ue_weight& e) { return e.weight > 0; })) {
      push_outcome(a, actuation_result::invalid, now, 0);
      return false;
    }
    uint64_t tgt = 0;
    switch (a.target) {
      case target_kind::next:
        tgt = now;
        break;
      case target_kind::at_tti: {
        // The nearest slot count with these low 32 bits, at most 2^31 slots either side of now.
        const auto delta = static_cast<int32_t>(static_cast<uint32_t>(a.target_value) - static_cast<uint32_t>(now));
        tgt              = now + static_cast<uint64_t>(static_cast<int64_t>(delta));
        break;
      }
      case target_kind::at_count:
        tgt = a.target_value;
        break;
      case target_kind::after:
        if (a.target_value == 0) {
          push_outcome(a, actuation_result::invalid, now, 0);
          return false;
        }
        tgt = now + a.target_value;
        break;
      default:
        push_outcome(a, actuation_result::invalid, now, 0);
        return false;
    }
    if (tgt < now) {
      push_outcome(a, actuation_result::target_slot_missed, now, tgt);
      return false;
    }
    if (tgt - now > max_lead_slots) {
      push_outcome(a, actuation_result::discarded, now, tgt);
      return false;
    }
    // A pending actuation for the same slot is replaced: the later one wins, as in the control codelet's ring.
    auto it = std::find_if(pending.begin(), pending.end(), [tgt](const entry& e) { return e.target == tgt; });
    if (it != pending.end()) {
      push_outcome(it->act, actuation_result::superseded, now, it->target);
      it->act = a;
      return true;
    }
    if (pending.full()) {
      push_outcome(a, actuation_result::discarded, now, tgt);
      return false;
    }
    // Keep the pending list ordered by target slot.
    auto pos = std::find_if(pending.begin(), pending.end(), [tgt](const entry& e) { return e.target > tgt; });
    pending.insert(pos, entry{tgt, a});
    return true;
  }

  /// Applies what is due in this slot and returns the actuation in force, or nullptr for the stock scheduler.
  const actuation* on_slot()
  {
    applied_now = false;
    // The actuation in force expires at the end of its validity.
    if (active.has_value() and now >= active_until) {
      push_outcome(*active, actuation_result::expired, now, active_target);
      active.reset();
    }
    // Targets that fell into slots that were skipped are missed.
    while (not pending.empty() and pending.front().target < now) {
      push_outcome(pending.front().act, actuation_result::target_slot_missed, now, pending.front().target);
      pending.erase(pending.begin());
    }
    if (not pending.empty() and pending.front().target == now) {
      if (active.has_value()) {
        push_outcome(*active, actuation_result::superseded, now, active_target);
      }
      active        = pending.front().act;
      active_target = now;
      active_until  = now + std::max<uint32_t>(1U, active->validity_slots);
      pending.erase(pending.begin());
      applied_now = true;
      push_outcome(*active, actuation_result::applied, now, now);
    }
    return active.has_value() ? &*active : nullptr;
  }

  /// Status of this slot as the EdgeRIC-RT report states it: HIT when an actuation was applied in it, HOLD when one
  /// applied earlier is still in force, NONE otherwise.
  slot_status status() const
  {
    return applied_now ? slot_status::hit : (active.has_value() ? slot_status::hold : slot_status::none);
  }

  /// Drops everything, e.g. when the control codelet is unloaded. Pending and active actuations end as discarded.
  void clear()
  {
    for (const entry& e : pending) {
      push_outcome(e.act, actuation_result::discarded, now, e.target);
    }
    pending.clear();
    if (active.has_value()) {
      push_outcome(*active, actuation_result::discarded, now, active_target);
      active.reset();
    }
    applied_now = false;
  }

  /// Target slot of the actuation in force (meaningful while on_slot() returns one).
  uint64_t                      active_target_count() const { return active_target; }
  bool                          idle() const { return pending.empty() and not active.has_value(); }
  unsigned                      nof_pending() const { return pending.size(); }
  const mailbox_counters&       get_counters() const { return counters; }
  span<const actuation_outcome> outcomes() const { return outcome_list; }
  void                          clear_outcomes() { outcome_list.clear(); }
  /// Outcomes that did not fit between two drains.
  uint32_t nof_lost_outcomes() const { return lost_outcomes; }

private:
  struct entry {
    uint64_t  target;
    actuation act;
  };

  void push_outcome(const actuation& a, actuation_result r, uint64_t slot, uint64_t target)
  {
    switch (r) {
      case actuation_result::applied:
        ++counters.n_hit;
        break;
      case actuation_result::target_slot_missed:
        ++counters.n_late;
        break;
      case actuation_result::superseded:
        ++counters.n_overwritten;
        break;
      case actuation_result::invalid:
        ++counters.n_bad;
        break;
      case actuation_result::discarded:
        ++counters.n_early;
        break;
      case actuation_result::expired:
        break;
    }
    if (outcome_list.full()) {
      ++lost_outcomes;
      return;
    }
    outcome_list.push_back(actuation_outcome{a.request_id, r, a.kind, slot, target});
  }

  uint64_t                                             now = 0;
  static_vector<entry, max_pending>                    pending;
  std::optional<actuation>                             active;
  uint64_t                                             active_target = 0;
  uint64_t                                             active_until  = 0;
  bool                                                 applied_now   = false;
  mailbox_counters                                     counters;
  static_vector<actuation_outcome, max_outcomes>       outcome_list;
  uint32_t                                             lost_outcomes = 0;
};

} // namespace edgeric_rt
} // namespace ocudu
