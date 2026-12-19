"""Runs inside $COMMAND_STUDIO_HOME/envs/audio (torch, diffusers): one sound from a prompt.

    python audio_run.py --model audioldm|audioldm2|stable-audio --prompt TEXT --seconds S --steps N
                        --seed N --output out.wav

audioldm: cvssp/audioldm-s-full-v2, audioldm2: cvssp/audioldm2 (both CC BY-NC-SA 4.0: private
use; 16 kHz; not gated).
stable-audio: stabilityai/stable-audio-open-1.0 (44.1 kHz stereo), gated: the owner accepts its
licence on Hugging Face and logs in (`hf auth login`) first.
Runs on the Mac's GPU (MPS) in float32; prints NN% while sampling.
"""
import argparse
import sys

import numpy as np
import soundfile
import torch

MODELS = {"audioldm": "cvssp/audioldm-s-full-v2", "audioldm2": "cvssp/audioldm2",
          "stable-audio": "stabilityai/stable-audio-open-1.0"}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--model", default="audioldm", choices=sorted(MODELS))
    parser.add_argument("--prompt", required=True)
    parser.add_argument("--negative", default="low quality, noise, music, speech")
    parser.add_argument("--seconds", type=float, default=3.0)
    parser.add_argument("--steps", type=int, default=100)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--output", required=True)
    args = parser.parse_args()
    device = "mps" if torch.backends.mps.is_available() else "cpu"
    generator = torch.Generator("cpu").manual_seed(args.seed)

    def step(pipe, index, timestep, kwargs):
        print("%d%%" % int(100 * (index + 1) / args.steps), flush=True)
        return kwargs

    if args.model in ("audioldm", "audioldm2"):
        from diffusers import AudioLDM2Pipeline, AudioLDMPipeline
        kind = AudioLDMPipeline if args.model == "audioldm" else AudioLDM2Pipeline
        pipe = kind.from_pretrained(MODELS[args.model], torch_dtype=torch.float32).to(device)
        out = pipe(args.prompt, negative_prompt=args.negative, num_inference_steps=args.steps,
                   audio_length_in_s=max(args.seconds, 1.0), num_waveforms_per_prompt=1,
                   generator=generator, callback=lambda i, t, latents: print("%d%%" % int(100 * (i + 1) / args.steps), flush=True))
        audio, rate = out.audios[0], 16000             # (AudioLDM's vocoder is 16 kHz)
    else:
        from diffusers import StableAudioPipeline
        pipe = StableAudioPipeline.from_pretrained(MODELS[args.model], torch_dtype=torch.float32).to(device)
        out = pipe(args.prompt, negative_prompt=args.negative, num_inference_steps=args.steps,
                   audio_end_in_s=min(max(args.seconds, 1.0), 47.0), num_waveforms_per_prompt=1,
                   generator=generator, callback_on_step_end=step)
        audio = out.audios[0].T.float().cpu().numpy()
        rate = pipe.vae.sampling_rate
    audio = np.asarray(audio, dtype=np.float32)
    if not np.isfinite(audio).all() or np.abs(audio).max() < 1e-4:
        print("the model made silence or NaNs", file=sys.stderr)
        sys.exit(1)
    soundfile.write(args.output, audio, rate, subtype="PCM_16")
    print("wrote %s (%.2f s at %d Hz)" % (args.output, len(audio) / rate, rate), flush=True)


if __name__ == "__main__":
    main()
