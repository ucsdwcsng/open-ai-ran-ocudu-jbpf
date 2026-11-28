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

} // namespace edgeric_rt
} // namespace ocudu
