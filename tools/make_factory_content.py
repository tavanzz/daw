#!/usr/bin/env python3
"""The factory presets embedded in the app: a drum kit synthesised here (no recorded
or third-party sounds) and a few synth presets. Writes controller/factory/, the same
bytes on every run. A file is named "<type>--<name>"; the app installs it under the
presets' folder of that type."""

import json
import math
import pathlib
import random
import struct
import wave

RATE = 44100
OUT = pathlib.Path(__file__).resolve().parent.parent / "controller" / "factory"


def envelope(i, seconds):
    """Falls by 60 dB over the sound's length."""
    return math.exp(-6.9 * i / (seconds * RATE))


def tone(seconds, start, end, sweep, gain=1.0):
    """A sine whose pitch falls from start to end Hz, sweep seconds to fall by 1/e."""
    out, phase = [], 0.0
    for i in range(int(seconds * RATE)):
        hz = end + (start - end) * math.exp(-i / (sweep * RATE))
        phase += 2.0 * math.pi * hz / RATE
        out.append(gain * math.sin(phase) * envelope(i, seconds))
    return out


def noise(seconds, seed, high_pass, gain=1.0):
    """White noise through a one-pole high-pass at high_pass Hz."""
    source = random.Random(seed)
    keep = math.exp(-2.0 * math.pi * high_pass / RATE)
    out, last_in, last_out = [], 0.0, 0.0
    for i in range(int(seconds * RATE)):
        value = source.uniform(-1.0, 1.0)
        last_out = keep * (last_out + value - last_in)
        last_in = value
        out.append(gain * last_out * envelope(i, seconds))
    return out


def metal(seconds, base, gain):
    """Square waves at inharmonic ratios: the ring of cymbals."""
    ratios = (2.0, 3.0, 4.16, 5.43, 6.79, 8.21)
    return [gain * envelope(i, seconds) / len(ratios)
            * sum(1.0 if math.sin(2.0 * math.pi * base * r * i / RATE) >= 0 else -1.0 for r in ratios)
            for i in range(int(seconds * RATE))]


def mix(*parts):
    length = max(len(part) for part in parts)
    return [sum(part[i] for part in parts if i < len(part)) for i in range(length)]


def clap():
    burst = noise(0.012, 7, 900.0)
    gap = int(0.011 * RATE)
    out = [0.0] * (2 * gap + len(burst))
    for n in range(3):
        for i, value in enumerate(burst):
            out[n * gap + i] += value
    return out + noise(0.22, 8, 900.0, 0.7)


KIT = [
    ("Kick", mix(tone(0.45, 160.0, 48.0, 0.035), noise(0.006, 1, 2000.0, 0.3))),
    ("Rim", mix(tone(0.05, 1700.0, 1700.0, 1.0, 0.7), noise(0.02, 2, 3000.0, 0.4))),
    ("Snare", mix(tone(0.14, 240.0, 180.0, 0.02, 0.6), noise(0.22, 3, 1500.0, 0.7))),
    ("Clap", clap()),
    ("Tight snare", mix(tone(0.08, 320.0, 220.0, 0.01, 0.6), noise(0.12, 4, 2500.0, 0.7))),
    ("Floor tom", tone(0.5, 130.0, 80.0, 0.05, 0.9)),
    ("Closed hat", mix(noise(0.07, 5, 7000.0, 0.6), metal(0.05, 400.0, 0.2))),
    ("Low tom", tone(0.45, 160.0, 100.0, 0.05, 0.9)),
    ("Pedal hat", mix(noise(0.12, 6, 6000.0, 0.5), metal(0.08, 390.0, 0.2))),
    ("Mid tom", tone(0.4, 200.0, 125.0, 0.05, 0.9)),
    ("Open hat", mix(noise(0.5, 9, 7000.0, 0.5), metal(0.4, 400.0, 0.2))),
    ("High mid tom", tone(0.35, 250.0, 155.0, 0.05, 0.9)),
    ("High tom", tone(0.3, 300.0, 195.0, 0.05, 0.9)),
    ("Crash", mix(noise(1.4, 10, 3500.0, 0.6), metal(1.2, 330.0, 0.25))),
    ("Top tom", tone(0.28, 370.0, 240.0, 0.05, 0.9)),
    ("Ride", mix(metal(0.9, 520.0, 0.35), noise(0.6, 11, 8000.0, 0.15))),
]

SYNTH = {
    "Warm pad": {"ampAttack": 600, "ampRelease": 1500, "cutoff": 1200, "filterEnvelope": 6,
                 "osc2Fine": 12, "resonance": 10},
    "Deep bass": {"osc1Octave": 2, "osc2Octave": 2, "osc2Wave": 3, "cutoff": 300, "filterEnvelope": 30,
                  "modDecay": 250, "modSustain": 10, "voiceMode": 1, "ampRelease": 80},
    "Pluck": {"ampDecay": 350, "ampSustain": 0, "ampRelease": 200, "cutoff": 500, "filterEnvelope": 48,
              "modDecay": 220, "modSustain": 0},
    "Lead": {"osc1Wave": 3, "osc1Width": 30, "voiceMode": 2, "glide": 60, "cutoff": 3500,
             "resonance": 35, "lfoToPitch": 12, "lfoRate": 5.5},
}


def write_wav(path, samples):
    peak = max(abs(value) for value in samples)
    fade = int(0.002 * RATE)
    frames = bytearray()
    for i, value in enumerate(samples):
        value *= 0.8 / peak * min(1.0, (len(samples) - 1 - i) / fade)
        frames += struct.pack("<h", round(value * 32767))
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(bytes(frames))


def preset(kind, parameters, files=None):
    effect = {"type": kind, "parameters": parameters}
    if files:
        effect["files"] = files
    return json.dumps({"presetVersion": 1, "effect": effect}, indent=2) + "\n"


def main():
    OUT.mkdir(exist_ok=True)
    for old in OUT.iterdir():
        old.unlink()
    files = {}
    for pad, (name, samples) in enumerate(KIT, start=1):
        file_name = f"pad{pad} {name}.wav"
        write_wav(OUT / f"drums--{file_name}", samples)
        files[f"pad{pad}"] = f"Factory kit samples/{file_name}"
    (OUT / "drums--Factory kit.micpreset").write_text(preset("drums", {}, files), newline="\n")
    for name, parameters in SYNTH.items():
        (OUT / f"synth--{name}.micpreset").write_text(preset("synth", parameters), newline="\n")


if __name__ == "__main__":
    main()
