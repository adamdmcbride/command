// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Adam McBride. MIT: the terms are in LICENSE-MIT.txt beside this file.
// See apple_device.h: on systems that are not Apple's nothing is read.
#include "apple_device.h"

#if !defined(__APPLE__)
namespace apple {

Device Read() { return Device(); }
Process ReadProcess() { return Process(); }

}  // namespace apple
#endif
