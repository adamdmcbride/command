// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct XePacer XePacer;
// Call after the native display link fails. Returns null when the provider
// does not match. Keep the pacer on one rendering thread.
XePacer *xePacerCreate(uint64_t panelRegistryID, int nativeLinkAvailable);
void xePacerRelease(XePacer *);
void xePacerReset(XePacer *);
int xePacerWait(XePacer *);
#ifdef __cplusplus
}
#endif
