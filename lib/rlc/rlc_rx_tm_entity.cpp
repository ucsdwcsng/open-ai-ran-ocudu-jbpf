// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#include "rlc_rx_tm_entity.h"

#ifdef JBPF_ENABLED
#include "jbpf_srsran_hooks.h"
#endif

using namespace ocudu;

rlc_rx_tm_entity::rlc_rx_tm_entity(gnb_du_id_t                       gnb_du_id,
                                   du_ue_index_t                     ue_index,
                                   rb_id_t                           rb_id,
                                   const rlc_rx_tm_config&           config,
                                   rlc_rx_upper_layer_data_notifier& upper_dn_,
                                   rlc_bearer_metrics_collector&     metrics_coll_,
                                   rlc_pcap&                         pcap_,
                                   task_executor&                    ue_executor,
                                   timer_manager&                    timers) :
  rlc_rx_entity(gnb_du_id, ue_index, rb_id, upper_dn_, metrics_coll_, pcap_, ue_executor, timers),
  cfg(config),
  pcap_context(ue_index, rb_id, /* is_uplink */ true)
{
  metrics.metrics_set_mode(rlc_mode::tm);
  logger.log_info("RLC TM created. {}", cfg);

#ifdef JBPF_ENABLED
  {
    struct jbpf_rlc_ctx_info jbpf_ctx = {0};
    jbpf_ctx.ctx_id = 0;    /* Context id (could be implementation specific) */
    jbpf_ctx.gnb_du_id = (uint64_t)jbpf_gnb_du_id;
    jbpf_ctx.du_ue_index = jbpf_ue_index;
    jbpf_ctx.is_srb = jbpf_rb_id.is_srb();
    jbpf_ctx.rb_id = jbpf_rb_id.is_srb() ? srb_id_to_uint(jbpf_rb_id.get_srb_id())
                                    : to_underlying(jbpf_rb_id.get_drb_id());
    jbpf_ctx.direction = JBPF_UL;
    jbpf_ctx.rlc_mode = JBPF_RLC_MODE_TM;
    hook_rlc_ul_creation(&jbpf_ctx);
  }
#endif
}

void rlc_rx_tm_entity::handle_pdu(byte_buffer_slice buf)
{
  size_t pdu_len = buf.length();
  metrics.metrics_add_pdus(1, pdu_len);
  if (pdu_len == 0) {
    logger.log_warning("Dropped empty PDU.");
    return;
  }

  pcap.push_pdu(pcap_context, buf);

  expected<byte_buffer_chain> sdu = byte_buffer_chain::create(std::move(buf));
  if (!sdu) {
    logger.log_error("Dropped SDU, failed to create SDU buffer. sdu_len={}", pdu_len);
    metrics.metrics_add_lost_pdus(1);
    return;
  }

#ifdef JBPF_ENABLED
  {
    struct jbpf_rlc_ctx_info jbpf_ctx = {0};
    jbpf_ctx.ctx_id = 0;    /* Context id (could be implementation specific) */
    jbpf_ctx.gnb_du_id = (uint64_t)jbpf_gnb_du_id;
    jbpf_ctx.du_ue_index = jbpf_ue_index;
    jbpf_ctx.is_srb = jbpf_rb_id.is_srb();
    jbpf_ctx.rb_id = jbpf_rb_id.is_srb() ? srb_id_to_uint(jbpf_rb_id.get_srb_id())
                                    : to_underlying(jbpf_rb_id.get_drb_id());
    jbpf_ctx.direction = JBPF_UL;
    jbpf_ctx.rlc_mode = JBPF_RLC_MODE_TM;
    hook_rlc_ul_sdu_delivered(&jbpf_ctx, 0, sdu.value().length(), 0);
  }
#endif

  logger.log_info(sdu.value().begin(), sdu.value().end(), "RX SDU. sdu_len={}", sdu.value().length());
  metrics.metrics_add_sdus(1, sdu.value().length());
  upper_dn.on_new_sdu(std::move(sdu.value()));
}
