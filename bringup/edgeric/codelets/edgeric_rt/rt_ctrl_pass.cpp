// Copyright (c) Microsoft Corporation. Licensed under the MIT license.
//
// rt_ctrl_pass - control intake of the slot service model: any kind of actuation, passed through unread.
//
// HOOK: mac_sched_slot_ctrl (CONTROL; once per cell per slot, before DL scheduling).
//
// Each slot it drains up to RT_MAX_SUBMIT messages from rt_actuation_in and hands each to the gNB's slot mailbox
// exactly as it arrived. A message is one rt_actuation, the gNB's own record: the dApp sets the kind, the target
// and the validity, and the mailbox judges them. It applies an actuation at the start of its target slot and
// reports one outcome for each (mac_sched_slot_control_applied); one it cannot use, an unknown kind included, is
// reported as invalid.
//
// rt_ctrl_mbx is the same intake for the 168-byte rt_action_msg of the jrtc bridge, which it translates and marks
// as DL weights. This codelet translates nothing, so a new kind of actuation needs no change here.
//
// Needs a gNB with the slot mailbox (jbpf_mac_sched_slot_ctrl_info of 928 bytes): on an older gNB the context is too
// short, the codelet does nothing, and the stock scheduler runs.

#include <linux/bpf.h>
#include <string.h>

#include "jbpf_srsran_contexts.h"
#include "rt_wire.h"

#include "../utils/misc_utils.h"

#define SEC(NAME) __attribute__((section(NAME), used))

#include "jbpf_defs.h"
#include "jbpf_helper.h"

jbpf_control_input_map(rt_actuation_in, rt_actuation, 64);

// Receive buffer (keeps the 176-byte message off the 512-byte eBPF stack).
struct jbpf_load_map_def SEC("maps") rt_scratch = {
    .type        = JBPF_MAP_TYPE_ARRAY,
    .key_size    = sizeof(uint32_t),
    .value_size  = sizeof(struct rt_actuation),
    .max_entries = 1,
};

extern "C" SEC("jbpf_srsran_generic")
uint64_t jbpf_main(void* state)
{
    struct jbpf_ran_generic_ctx* ctx = (jbpf_ran_generic_ctx*)state;

    struct rt_ctrl_ctx_v2* ci = (struct rt_ctrl_ctx_v2*)ctx->data;
    if (reinterpret_cast<uint8_t*>(ci) + sizeof(struct rt_ctrl_ctx_v2) > reinterpret_cast<uint8_t*>(ctx->data_end)) {
        return JBPF_CODELET_FAILURE; // a gNB without the slot mailbox
    }

    uint32_t             zero = 0;
    struct rt_actuation* m    = (struct rt_actuation*)jbpf_map_lookup_elem(&rt_scratch, &zero);
    if (!m) {
        return JBPF_CODELET_FAILURE;
    }

    ci->v1.status = RT_STATUS_NONE;
    ci->api       = RT_API_MAILBOX;
    uint32_t n    = 0;
#pragma unroll
    for (int i = 0; i < RT_MAX_SUBMIT; i++) {
        if (jbpf_control_input_receive(&rt_actuation_in, m, sizeof(struct rt_actuation)) <= 0) {
            break;
        }
        ci->submit[i] = *m;
        n             = i + 1;
    }
    ci->n_submit = n;
    return JBPF_CODELET_SUCCESS;
}
