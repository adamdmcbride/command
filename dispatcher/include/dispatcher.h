/* The dispatcher: for every drawing job, which implementation draws it, on which part of the
 * machine, and why. Ours is the default; another gets a job only where it measurably beats ours on
 * this machine. It draws nothing and knows no engine and no game. docs/DISPATCHER.md.
 *
 * One call does everything, in lines of text (the words are in docs/DISPATCHER.md), so that C, C++,
 * Rust and scripts all use the same one. Not for several threads at once. */
#ifndef DISPATCHER_H
#define DISPATCHER_H
#ifdef __cplusplus
extern "C" {
#endif

typedef struct Dispatcher Dispatcher;

Dispatcher *dispatcher_new(void);
void dispatcher_free(Dispatcher *);

/* Any number of lines. The answer is good until the next call. A line that is not understood
 * answers "error: ..." and changes nothing. */
const char *dispatcher_say(Dispatcher *, const char *lines);

/* Once a frame, cheap (no text). `can_switch`: nobody would see a change now. Returns 1 when
 * dispatcher_say(d, "switch") has a change to make. */
int dispatcher_frame(Dispatcher *, float cpu_ms, float gpu_ms, float target_ms, int can_switch);

#ifdef __cplusplus
}
#endif
#endif
