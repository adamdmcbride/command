// Every 3D game's frame rate, kept steady by itself; and what a frame's time goes to.
#pragma once
#include <cstdint>

struct CommandFrame { // milliseconds
	double whole = 0, physics = 0, scripts = 0, drawing = 0, gpu = 0;
	double cpu() const { return physics + scripts + drawing; }
};
// Begins to measure; the engine's loop calls command_frame() at the end of each frame.
int64_t command_draw_pipelines();
void command_measure();
void command_frame();
const CommandFrame &command_last_frame();
