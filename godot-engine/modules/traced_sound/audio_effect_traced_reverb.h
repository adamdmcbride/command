/**************************************************************************/
/*  audio_effect_traced_reverb.h                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#pragma once

#include "core/templates/safe_refcount.h"
#include "servers/audio/audio_effect.h"

// A room's echo (RT-SOUND): a network of sixteen delay lines fed back through a Hadamard matrix, each line
// losing energy so that the whole dies away in the time given for low, middle and high notes (Jot and
// Chaigne 1991; the shape of Steam Audio's parametric reverb). What it returns holds as much energy as
// what it is given, whatever the decay, so the amount sent to it sets how loud the room is.
class AudioEffectTracedReverb;

class AudioEffectTracedReverbInstance : public AudioEffectInstance {
	GDCLASS(AudioEffectTracedReverbInstance, AudioEffectInstance);
	friend class AudioEffectTracedReverb;

	static constexpr int LINES = 16;
	static constexpr int LINE_SIZE = 8192; // Frames; a power of two.

	Ref<AudioEffectTracedReverb> base;
	LocalVector<float> memory;
	float low[LINES] = {};
	float high[LINES] = {};
	bool cleared = true;
	uint32_t pos = 0;

public:
	virtual void process(const AudioFrame *p_src_frames, AudioFrame *p_dst_frames, int p_frame_count) override;
	virtual bool process_silence() const override { return true; }
	AudioEffectTracedReverbInstance();
};

class AudioEffectTracedReverb : public AudioEffect {
	GDCLASS(AudioEffectTracedReverb, AudioEffect);
	friend class AudioEffectTracedReverbInstance;

	SafeNumeric<float> decay{ 0.0f };
	SafeNumeric<float> decay_low{ 0.0f };
	SafeNumeric<float> decay_high{ 0.0f };
	SafeNumeric<float> spacing{ 0.02f };

protected:
	static void _bind_methods();

public:
	Ref<AudioEffectInstance> instantiate() override;

	void set_decay(float p_seconds) { decay.set(CLAMP(p_seconds, 0.0f, 20.0f)); }
	float get_decay() const { return decay.get(); }
	void set_decay_low(float p_seconds) { decay_low.set(CLAMP(p_seconds, 0.0f, 20.0f)); }
	float get_decay_low() const { return decay_low.get(); }
	void set_decay_high(float p_seconds) { decay_high.set(CLAMP(p_seconds, 0.0f, 20.0f)); }
	float get_decay_high() const { return decay_high.get(); }
	void set_spacing(float p_seconds) { spacing.set(CLAMP(p_seconds, 0.002f, 0.08f)); }
	float get_spacing() const { return spacing.get(); }
};
