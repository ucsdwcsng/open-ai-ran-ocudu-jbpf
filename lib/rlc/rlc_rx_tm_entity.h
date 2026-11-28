// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#pragma once

#include "rlc_rx_entity.h"

#ifdef JBPF_ENABLED
#include "jbpf_srsran_hooks.h"
#endif

namespace ocudu {

class rlc_rx_tm_entity : public rlc_rx_entity
{
public:
  rlc_rx_tm_entity(gnb_du_id_t                       gnb_du_id,
                   du_ue_index_t                     ue_index,
                   rb_id_t                           rb_id,
                   const rlc_rx_tm_config&           config,
                   rlc_rx_upper_layer_data_notifier& upper_dn_,
                   rlc_bearer_metrics_collector&     metrics_coll_,
                   rlc_pcap&                         pcap_,
                   task_executor&                    ue_executor,
                   timer_manager&                    timers);

#ifdef JBPF_ENABLED
  ~rlc_rx_tm_entity() override {
    struct jbpf_rlc_ctx_info jbpf_ctx = {0};
    jbpf_ctx.ctx_id = 0;
    jbpf_ctx.gnb_du_id = (uint64_t)jbpf_gnb_du_id;
    jbpf_ctx.du_ue_index = jbpf_ue_index;
    jbpf_ctx.is_srb = jbpf_rb_id.is_srb();
    jbpf_ctx.rb_id = jbpf_rb_id.is_srb() ? srb_id_to_uint(jbpf_rb_id.get_srb_id())
                                    : to_underlying(jbpf_rb_id.get_drb_id());
    jbpf_ctx.direction = JBPF_UL;
    jbpf_ctx.rlc_mode = JBPF_RLC_MODE_TM;
    hook_rlc_ul_deletion(&jbpf_ctx);
  }
#endif

  void stop() final
  {
    // Stop all timers.
    high_metrics_timer.stop();
  }

  // Interfaces for higher layers
  void handle_pdu(byte_buffer_slice buf) override;

private:
  // Config storage
  const rlc_rx_tm_config cfg;

  pcap_rlc_pdu_context pcap_context;
};

} // namespace ocudu
