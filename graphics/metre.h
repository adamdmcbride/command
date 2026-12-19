// How many of the game's units make a metre: one setting for all the graphics. CommandWorld.set_metre sets it.
#pragma once

namespace command {
inline float metre = 1;
// Tells the effects of every world (effects/native/stage.cpp).
void effects_take_metre();
} // namespace command
