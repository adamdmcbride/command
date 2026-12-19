// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct XeRefresh XeRefresh;
// Create and wait on one producer thread. Recreate after mode change or sleep.
// Supply a validated XeGfx panel ID for the fallback, or zero to use only CoreVideo.
XeRefresh *xeRefreshCreate(uint32_t displayID,uint64_t panelID);
// Select the main display and allow a fallback for one unambiguous XeGfx panel.
XeRefresh *xeRefreshCreateMain(void);
int xeRefreshWait(XeRefresh *);
const char *xeRefreshSource(const XeRefresh *);
void xeRefreshRelease(XeRefresh *);
#ifdef __cplusplus
}
#endif
