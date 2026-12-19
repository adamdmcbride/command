/**************************************************************************/
/*  audio_effect_traced_reverb.cpp                                        */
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

#include "audio_effect_traced_reverb.h"

#include "core/object/class_db.h"
#include "servers/audio/audio_server.h"

// The lines' lengths, in frames at the longest spacing: primes spread evenly over a little more than two octaves.
static const int LINE_LENGTHS[16] = { 1499, 1693, 1913, 2143, 2383, 2633, 2909, 3187, 3499, 3821, 4159, 4513, 4889, 5281, 5693, 6131 };
static constexpr float LOW_HZ = 800.0f;
static constexpr float HIGH_HZ = 8000.0f;

AudioEffectTracedReverbInstance::AudioEffectTracedReverbInstance() {
	memory.resize(LINES * LINE_SIZE);
	memset(memory.ptr(), 0, memory.size() * sizeof(float));
}

void AudioEffectTracedReverbInstance::process(const AudioFrame *p_src_frames, AudioFrame *p_dst_frames, int p_frame_count) {
	const float decay = base->decay.get();
	if (decay < 0.02f) {
		for (int i = 0; i < p_frame_count; i++) {
			p_dst_frames[i] = AudioFrame(0, 0);
		}
		// (the room's echo goes with the room)
		if (!cleared) {
			memset(memory.ptr(), 0, memory.size() * sizeof(float));
			cleared = true;
		}
		return;
	}
	const float rate = AudioServer::get_singleton()->get_mix_rate();
	cleared = false;
	const float decay_low = CLAMP(base->decay_low.get(), 0.02f, 20.0f);
	const float decay_high = CLAMP(base->decay_high.get(), 0.02f, 20.0f);
	// Walls nearer together answer sooner: the lines shorten by steps, so a small change leaves them be.
	float scale = 1.0f;
	while (scale > 0.125f && base->spacing.get() * rate < 3459.0f * scale * 0.6f) {
		scale *= 0.5f;
	}

	int length[LINES];
	float gain[LINES];
	float low_ratio[LINES]; // Of each line's gain for the low and the high notes, against the middle ones.
	float high_ratio[LINES];
	float mean = 0.0f;
	for (int i = 0; i < LINES; i++) {
		length[i] = int(LINE_LENGTHS[i] * scale) | 1;
		const float of = -3.0f * length[i] / rate;
		gain[i] = Math::pow(10.0f, of / decay);
		low_ratio[i] = Math::pow(10.0f, of / decay_low) / gain[i];
		high_ratio[i] = Math::pow(10.0f, of / decay_high) / gain[i];
		mean += gain[i] * gain[i] / LINES;
	}
	const float low_step = 1.0f - Math::exp(-float(Math::TAU) * LOW_HZ / rate);
	const float high_step = 1.0f - Math::exp(-float(Math::TAU) * MIN(HIGH_HZ, rate * 0.45f) / rate);
	// The energy of the whole echo of one unit in is 1 (middle notes), half in each ear.
	const float level = Math::sqrt(0.5f * LINES * (1.0f - mean) / MAX(mean, 1e-6f)) * 0.25f;

	float *m = memory.ptr();
	for (int f = 0; f < p_frame_count; f++) {
		const float in = (p_src_frames[f].left + p_src_frames[f].right) * float(Math::SQRT12);
		float v[LINES];
		float left = 0.0f, right = 0.0f;
		for (int i = 0; i < LINES; i++) {
			const float x = m[i * LINE_SIZE + ((pos - length[i]) & (LINE_SIZE - 1))] * gain[i];
			low[i] += (x - low[i]) * low_step;
			const float y = x + (low_ratio[i] - 1.0f) * low[i];
			high[i] += (y - high[i]) * high_step;
			v[i] = y * high_ratio[i] + (1.0f - high_ratio[i]) * high[i];
			left += (i & 1) ? -v[i] : v[i];
			right += (i & 2) ? -v[i] : v[i];
		}
		for (int step = 1; step < LINES; step <<= 1) {
			for (int i = 0; i < LINES; i++) {
				if (!(i & step)) {
					const float a = v[i], b = v[i | step];
					v[i] = a + b;
					v[i | step] = a - b;
				}
			}
		}
		for (int i = 0; i < LINES; i++) {
			m[i * LINE_SIZE + (pos & (LINE_SIZE - 1))] = v[i] * 0.25f + in * ((i & 4) ? -0.25f : 0.25f) + 1e-20f;
		}
		pos++;
		p_dst_frames[f] = AudioFrame(left * level, right * level);
	}
}

Ref<AudioEffectInstance> AudioEffectTracedReverb::instantiate() {
	Ref<AudioEffectTracedReverbInstance> ins;
	ins.instantiate();
	ins->base = Ref<AudioEffectTracedReverb>(this);
	return ins;
}

void AudioEffectTracedReverb::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_decay", "seconds"), &AudioEffectTracedReverb::set_decay);
	ClassDB::bind_method(D_METHOD("get_decay"), &AudioEffectTracedReverb::get_decay);
	ClassDB::bind_method(D_METHOD("set_decay_low", "seconds"), &AudioEffectTracedReverb::set_decay_low);
	ClassDB::bind_method(D_METHOD("get_decay_low"), &AudioEffectTracedReverb::get_decay_low);
	ClassDB::bind_method(D_METHOD("set_decay_high", "seconds"), &AudioEffectTracedReverb::set_decay_high);
	ClassDB::bind_method(D_METHOD("get_decay_high"), &AudioEffectTracedReverb::get_decay_high);
	ClassDB::bind_method(D_METHOD("set_spacing", "seconds"), &AudioEffectTracedReverb::set_spacing);
	ClassDB::bind_method(D_METHOD("get_spacing"), &AudioEffectTracedReverb::get_spacing);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "decay", PROPERTY_HINT_RANGE, "0,20,0.01,suffix:s"), "set_decay", "get_decay");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "decay_low", PROPERTY_HINT_RANGE, "0,20,0.01,suffix:s"), "set_decay_low", "get_decay_low");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "decay_high", PROPERTY_HINT_RANGE, "0,20,0.01,suffix:s"), "set_decay_high", "get_decay_high");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "spacing", PROPERTY_HINT_RANGE, "0.002,0.08,0.001,suffix:s"), "set_spacing", "get_spacing");
}
