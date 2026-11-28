// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#pragma once

#include "rlc_sdu_queue_lockfree.h"
#include "rlc_tx_entity.h"
#include "ocudu/support/executors/task_executor.h"
#include "fmt/base.h"

#ifdef JBPF_ENABLED
#include "jbpf_srsran_hooks.h"
#endif

namespace ocudu {

///
/// \brief TX state variables
/// Ref: 3GPP TS 38.322 version 16.2.0 Section 7.1
///
struct rlc_tx_um_state {
  ///
  /// \brief  TX_Next – UM send state variable
  /// It holds the value of the SN to be assigned for the next newly generated UMD PDU with
  /// segment. It is initially set to 0, and is updated after the UM RLC entity submits a UMD PDU
  /// including the last segment of an RLC SDU to lower layers.
  ///
  uint32_t tx_next = 0;
};

class rlc_tx_um_entity : public rlc_tx_entity
{
private:
  // Config storage
  const rlc_tx_um_config cfg;

  // TX state variables
  rlc_tx_um_state st;

  // TX SDU buffers
  rlc_sdu_queue_lockfree sdu_queue;
  rlc_sdu                sdu;
  uint32_t               next_so = 0; // The segment offset for the next generated PDU

  /// TX counter modulus
  const uint32_t mod;

  // Header sizes are computed upon construction based on SN length
  const uint32_t head_len_full;
  const uint32_t head_len_first;
  const uint32_t head_len_not_first;

  /// PDCP SN mask for efficient SDU discard across SN wraparound.
  const uint32_t pdcp_sn_mask;

  pcap_rlc_pdu_context pcap_context;

  // Storage for previous buffer state
  rlc_buffer_state prev_buffer_state = {};

  /// This flag is used to temporarily disable barring of huge buffer state notifications after seeing a small buffer
  /// state (<= MAX_DL_PDU_LENGTH) until sending at least one notification towards lower layer.
  bool suspend_bs_notif_barring = true;

  /// This atomic_flag indicates whether a buffer state update task has been queued but not yet run by pcell_executor.
  /// It helps to avoid queuing of redundant notification tasks in case of frequent changes of the buffer status.
  /// If the flag is set, no further notification needs to be scheduled, because the already queued task will pick the
  /// latest buffer state upon execution.
  std::atomic_flag pending_buffer_state = ATOMIC_FLAG_INIT;

public:
  rlc_tx_um_entity(gnb_du_id_t                          gnb_du_id,
                   du_ue_index_t                        ue_index,
                   rb_id_t                              rb_id_,
                   const rlc_tx_um_config&              config,
                   rlc_tx_upper_layer_data_notifier&    upper_dn_,
                   rlc_tx_upper_layer_control_notifier& upper_cn_,
                   rlc_tx_lower_layer_notifier&         lower_dn_,
                   rlc_bearer_metrics_collector&        metrics_coll_,
                   rlc_pcap&                            pcap_,
                   task_executor&                       pcell_executor_,
                   task_executor&                       ue_executor_,
                   timer_manager&                       timers);

#ifdef JBPF_ENABLED
  ~rlc_tx_um_entity() override {
    struct jbpf_rlc_ctx_info jbpf_ctx = {0};
    jbpf_ctx.ctx_id = 0;
    jbpf_ctx.gnb_du_id = (uint64_t)jbpf_gnb_du_id;
    jbpf_ctx.du_ue_index = jbpf_ue_index;
    jbpf_ctx.is_srb = rb_id.is_srb();
    jbpf_ctx.rb_id = rb_id.is_srb() ? srb_id_to_uint(rb_id.get_srb_id())
                                    : to_underlying(rb_id.get_drb_id());
    jbpf_ctx.direction = JBPF_DL;
    jbpf_ctx.rlc_mode = JBPF_RLC_MODE_UM;
    jbpf_ctx.u.um_tx.sdu_queue_info = {
        true,
        0,
        0};
    hook_rlc_dl_deletion(&jbpf_ctx);
  }
#endif

  void stop() final
  {
    // Stop all timers. Any queued handlers of timers that just expired before this call are canceled automatically
    if (not stopped) {
      high_metrics_timer.stop();
      // stop lower timers from cell executor
      if (!pcell_executor.execute([this]() { low_metrics_timer.stop(); })) {
        logger.log_error("Unable to stop lower timers.");
      }
      stopped = true;
    }
  }

  // Interfaces for higher layers
  void handle_sdu(byte_buffer sdu_buf, bool is_retx) override;
  void discard_sdu(uint32_t pdcp_sn_start, uint32_t block_size) override;

  // Interfaces for lower layers
  size_t           pull_pdu(span<uint8_t> mac_sdu_buf) noexcept override;
  rlc_buffer_state get_buffer_state() override;

private:
  bool get_si_and_expected_header_size(uint32_t      so,
                                       uint32_t      sdu_len,
                                       uint32_t      grant_len,
                                       rlc_si_field& si,
                                       uint32_t&     head_len) const;

  /// Called whenever the buffer state has been changed by upper layers (new SDUs or SDU discard) so that lower layers
  /// need to be informed about the new buffer state. This function defers the actual notification \c
  /// handle_changed_buffer_state to pcell_executor. The notification is discarded if another notification is already
  /// queued for execution. This function should not be called from \c pull_pdu, since the lower layer accounts for the
  /// amount of extracted data itself.
  ///
  /// Safe execution from: Any executor
  void handle_changed_buffer_state();

  /// Immediately informs the lower layer of the current buffer state. This function is called from pcell_executor and
  /// its execution is queued by \c handle_changed_buffer_state.
  ///
  /// Safe execution from: pcell_executor
  void update_mac_buffer_state() noexcept;

  void log_state(ocudulog::basic_levels level) { logger.log(level, "TX entity state. {} next_so={}", st, next_so); }

  bool stopped = false;
};

} // namespace ocudu

namespace fmt {
template <>
struct formatter<ocudu::rlc_tx_um_state> {
  template <typename ParseContext>
  auto parse(ParseContext& ctx)
  {
    return ctx.begin();
  }

  template <typename FormatContext>
  auto format(const ocudu::rlc_tx_um_state& st, FormatContext& ctx) const
  {
    return format_to(ctx.out(), "tx_next={}", st.tx_next);
  }
};

} // namespace fmt
