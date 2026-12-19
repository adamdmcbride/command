// SPDX-License-Identifier: MIT
#pragma once

#include "nir/nir_builder.h"

#ifdef __cplusplus
extern "C" {
#endif

bool command_lower_queries(nir_shader *shader, const char *backend, nir_address_format format);

struct command_children {
   nir_def *index[2];
   nir_def *entry[2];
};

void command_load_node(nir_builder *b, nir_def *address, nir_def **words, unsigned bytes);

void command_keep_child(nir_builder *b, struct command_children *children,
                        unsigned slot, nir_def *child, nir_def *active,
                        nir_def *near_t, nir_def *far_t, nir_def *limit);

nir_def *command_order_children(nir_builder *b, const struct command_children *children);

enum command_rt_event {
   COMMAND_BLAS,
   COMMAND_TLAS,
   COMMAND_QUERY_DISPATCH,
   COMMAND_TRACE_RAYS,
   COMMAND_EVENT_COUNT
};

void command_rt_record(enum command_rt_event event, unsigned x, unsigned y, unsigned z);

#ifdef __cplusplus
}
#endif
