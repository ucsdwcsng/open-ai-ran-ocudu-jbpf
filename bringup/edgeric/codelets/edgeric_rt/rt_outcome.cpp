// Copyright (c) Microsoft Corporation. Licensed under the MIT license.
//
// rt_outcome - EdgeRIC-RT per-actuation outcome (slot-mailbox model, v2).
//
// HOOK: mac_sched_slot_control_applied (once per outcome, from the scheduler). ctx.data points at the gNB's
// jbpf_mac_sched_slot_control_applied_info: which actuation, the slot the gNB acted in, the target slot it
// resolved and the result (applied, missed, superseded, expired, invalid or discarded). It goes out as is, so the
// app learns what became of every action by its request id.
//
// The gNB emits outcomes only while a codelet is attached to this hook. The verdicts themselves do not depend
// on it: the slot mailbox applies or drops an actuation the same way with or without this codelet.

#include <linux/bpf.h>
#include <string.h>

#include "jbpf_srsran_contexts.h"
#include "rt_wire.h"

#include "../utils/misc_utils.h"

#define SEC(NAME) __attribute__((section(NAME), used))

#include "jbpf_defs.h"
#include "jbpf_helper.h"

// One slot can end several actuations (up to RT_MAX_SUBMIT submitted, plus those it applies, supersedes or
// expires), so this holds many slots of outcomes if the consumer stalls.
jbpf_ringbuf_map(out_rt_outcome, rt_outcome_msg, 1024);

// Output back-off, as in rt_report: with no consumer every output fails and jbpf logs an error from the scheduler
// thread, so after RT_FAIL_STREAK failures in a row the codelet skips RT_SKIP_CALLS outcomes before trying again.
#define RT_FAIL_STREAK (8)
#define RT_SKIP_CALLS  (1000)

struct rt_outcome_state {
    uint32_t fail_streak;
    uint32_t skip;
    uint32_t sent;
    uint32_t failed;
};

struct jbpf_load_map_def SEC("maps") rt_outcome_state_map = {
    .type        = JBPF_MAP_TYPE_ARRAY,
    .key_size    = sizeof(uint32_t),
    .value_size  = sizeof(struct rt_outcome_state),
    .max_entries = 1,
};

extern "C" SEC("jbpf_srsran_generic")
uint64_t jbpf_main(void* state)
{
    struct jbpf_ran_generic_ctx* ctx = (jbpf_ran_generic_ctx*)state;

    void* info = (void*)ctx->data;
    if (reinterpret_cast<uint8_t*>(info) + sizeof(struct rt_outcome_msg) > reinterpret_cast<uint8_t*>(ctx->data_end)) {
        return JBPF_CODELET_FAILURE;
    }

    uint32_t                 zero = 0;
    struct rt_outcome_state* st   = (struct rt_outcome_state*)jbpf_map_lookup_elem(&rt_outcome_state_map, &zero);
    if (!st) {
        return JBPF_CODELET_FAILURE;
    }
    if (st->skip > 0) {
        st->skip--;
        return JBPF_CODELET_SUCCESS;
    }

    if (jbpf_ringbuf_output(&out_rt_outcome, info, sizeof(struct rt_outcome_msg)) < 0) {
        st->failed++;
        st->fail_streak++;
        if (st->fail_streak >= RT_FAIL_STREAK) {
            st->fail_streak = 0;
            st->skip        = RT_SKIP_CALLS;
        }
    } else {
        st->sent++;
        st->fail_streak = 0;
    }
    return JBPF_CODELET_SUCCESS;
}
