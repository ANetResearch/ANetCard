#!/usr/bin/env python3
"""Breaks an 8-bit style recording into its voices and writes them as a note table.

The card plays the table with its own voices (pulse lead, pulse chord stabs,
triangle bass) under the sound channel's data (docs/nearby.rst). Only numpy
and ffmpeg are needed:

    tools/melody/transcribe.py song.m4a --header firmware/main/assets/melody_data.h \
        --preview preview.wav --speed 0.75

Method: STFT (4096 / hop 256 at 22.05 kHz); tempo and grid phase from the
spectral flux; per 16th note an iterative multi-pitch estimate (harmonic
salience, strongest note removed, repeated); voices by register and level
(lead: the strong note at E♭4 or above, bass: A3 or below, chords: the weaker
notes between); notes snapped to the detected major key, one-step glitches
merged into the next note.

The note table carries the composition of the recording it came from: a
table made from a copyrighted song may be used for private tests only, not in
a published firmware, unless licensed.
"""
import argparse, json, subprocess, sys
import numpy as np

SR, N, HOP = 22050, 4096, 256
FPS = SR / HOP
NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B']


def name(m):
    return f"{NAMES[m % 12]}{m // 12 - 1}"


def load(path):
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-ac', '1', '-ar', str(SR), '-f', 'f32le', '-'],
                         check=True, capture_output=True).stdout
    return np.frombuffer(raw, dtype=np.float32)


def stft(x):
    win = np.hanning(N)
    frames = (len(x) - N) // HOP
    return np.array([np.abs(np.fft.rfft(x[i * HOP:i * HOP + N] * win)) for i in range(frames)], dtype=np.float32)


def grid(S):
    flux = np.concatenate([[0], np.maximum(np.diff(np.log1p(S * 10), axis=0), 0).sum(1)])
    t_end = len(flux) / FPS
    best = None
    for bpm in np.arange(60, 200, 0.5):
        six = 60 / bpm / 4
        for ph in np.arange(0, six, 0.01):
            idx = np.round(np.arange(ph, t_end, six) * FPS).astype(int)
            idx = idx[idx < len(flux)]
            sc = flux[idx].mean()
            if best is None or sc > best[0]:
                best = (sc, bpm, ph)
    _, bpm, _ = best
    # Refine around the best tempo.
    for b in np.arange(bpm - 0.6, bpm + 0.6, 0.02):
        six = 60 / b / 4
        for ph in np.arange(0, six, 0.004):
            idx = np.round(np.arange(ph, t_end, six) * FPS).astype(int)
            idx = idx[idx < len(flux)]
            sc = flux[idx].mean()
            if sc > best[0]:
                best = (sc, b, ph)
    # Half-tempo ambiguity: prefer 16ths of a beat between 90 and 180 bpm.
    _, bpm, ph = best
    while bpm < 90:
        bpm *= 2
    while bpm > 180:
        bpm /= 2
    return bpm, ph


def transcribe(S, bpm, ph):
    six = 60 / bpm / 4
    ph += 0.5 * six   # cells centred on the attacks
    gmax = S.max()
    binhz = SR / N
    cells = int((len(S) / FPS - ph) / six) - 1
    mids = np.arange(33, 92)
    f0s = 440 * 2 ** ((mids - 69) / 12)
    combs = [[(int(k * f0 / binhz), (f0 + 20) / (k * f0 + 320)) for k in range(1, 13) if k * f0 < 5000] for f0 in f0s]

    def salience(r):
        return np.array([sum(w * r[max(b - 1, 0):b + 3].max() for b, w in comb) for comb in combs])

    def fund(m):
        b = int(round(440 * 2 ** ((m - 69) / 12) / binhz))
        return slice(max(b - 1, 0), b + 2)

    def attack(c, m):
        i = int((ph + c * six) * FPS)
        pre = S[max(i - 3, 0):i, fund(m)].max(1).min() if i >= 3 else 0
        return S[i + 1:i + 4, fund(m)].max() > 2.0 * max(pre, 1e-9)

    lead, bass, chords = [], [], []
    for c in range(cells):
        i0 = int((ph + c * six) * FPS) + 1
        i1 = int((ph + (c + 1) * six) * FPS)
        r = S[i0:i1].mean(0).copy()
        found, base = [], None
        for _ in range(6):
            sal = salience(r)
            j = int(sal.argmax())
            base = base or sal[j]
            if sal[j] < 0.12 * base or sal[j] < gmax * 0.01:
                break
            found.append((int(mids[j]), float(sal[j] / gmax)))
            for b, _w in combs[j]:
                r[max(b - 2, 0):b + 4] *= 0.1
        L = [x for x in found if x[0] >= 63 and x[1] >= 0.24]
        lm = max(L, key=lambda x: x[1])[0] if L else 0
        B = [x for x in found if x[0] <= 57 and x[1] >= 0.15]
        bm = max(B, key=lambda x: x[1])[0] if B else 0
        for track, m in ((lead, lm), (bass, bm)):
            if not m:
                continue
            if track and track[-1][2] == m and sum(track[-1][:2]) == c and not attack(c, m):
                track[-1][1] += 1
            else:
                track.append([c, 1, m])
        ch = sorted({x[0] for x in found if 58 <= x[0] <= 72 and 0.06 <= x[1] < 0.24 and x[0] != lm})
        prev = chords[-1][1] if chords and chords[-1][0] == c - 1 else []
        if ch and (ch != prev or any(attack(c, m) for m in ch)):
            chords.append([c, ch[-2:]])
    return {'bpm': bpm, 'cells': cells, 'lead': lead, 'bass': bass, 'chords': chords}


def key_of(t):
    weight = np.zeros(12)
    for c, d, m in t['lead'] + t['bass']:
        weight[m % 12] += d
    major = [0, 2, 4, 5, 7, 9, 11]
    tonic = max(range(12), key=lambda k: sum(weight[(k + s) % 12] for s in major))
    return tonic, {(tonic + s) % 12 for s in major}


def clean(t):
    tonic, scale = key_of(t)

    def snap(m):
        if m % 12 in scale:
            return m
        return m - 1 if (m - 1) % 12 in scale else m + 1

    for v in ('lead', 'bass'):
        out = []
        notes = t[v]
        for k, (c, d, m) in enumerate(notes):
            nxt = notes[k + 1] if k + 1 < len(notes) else None
            # A one-step attack glitch: a 16th a semitone off just before the real note.
            if d == 1 and nxt and nxt[0] == c + 1 and abs(nxt[2] - m) == 1:
                nxt[0], nxt[1] = c, nxt[1] + 1
                continue
            out.append([c, d, snap(m)])
        # Consecutive equal notes that touch without a new attack were merged already.
        t[v] = out
    t['chords'] = [[c, [snap(m) for m in ms]] for c, ms in t['chords']]
    t['key'] = ['C', 'D♭', 'D', 'E♭', 'E', 'F', 'G♭', 'G', 'A♭', 'A', 'B♭', 'B'][tonic] + ' major'
    return t


def legato(notes, longest=8):
    for k in range(len(notes) - 1):
        gap = notes[k + 1][0] - notes[k][0]
        if gap <= longest:
            notes[k][1] = gap
    return notes


def header(t, path, source):
    def rows(notes):
        return ',\n'.join('    {%d, %d, %d}' % (c, d, m) for c, d, m in notes)
    ch = ',\n'.join('    {%d, %d, %d}' % (c, ms[0], ms[1] if len(ms) > 1 else 0) for c, ms in t['chords'])
    text = f"""// Generated by tools/melody/transcribe.py from {source}; do not edit.
// {t['key']}, {t['bpm']:.2f} bpm, {t['cells']} sixteenths. Private test material:
// the composition belongs to its rights holder (docs/nearby.rst).
#pragma once
#include <cstdint>

namespace melody_data {{
struct Note {{ uint16_t cell; uint8_t length; uint8_t midi; }};
struct Chord {{ uint16_t cell; uint8_t a, b; }};
constexpr float kBpm = {t['bpm']:.3f}f;
constexpr int kCells = {t['cells']};
constexpr Note kLead[] = {{
{rows(t['lead'])}
}};
constexpr Note kBass[] = {{
{rows(t['bass'])}
}};
constexpr Chord kChords[] = {{
{ch}
}};
}}  // namespace melody_data
"""
    open(path, 'w').write(text)


def preview(t, path, speed, rate=48000):
    """Renders the table with the card's voices (melody.cc), for listening."""
    six = 60 / (t['bpm'] * speed) / 4
    total = int((t['cells'] + 4) * six * rate)
    y = np.zeros(total)

    def hz(m):
        return 440 * 2 ** ((m - 69) / 12)

    def voice(f, dur, harmonics, attack, decay, level):
        n = int(dur * rate)
        tt = np.arange(n) / rate
        w = sum(a * np.sin(2 * np.pi * k * f * tt) for k, a in harmonics(f))
        env = np.minimum(1, tt / attack) * np.exp(-tt / decay) * np.clip((dur - tt) / 0.010, 0, 1)
        return level * w * env

    # The card's voices (firmware/main/melody.cc): band-limited below 7 kHz so
    # the data band above 17 kHz stays clear.
    def square(f):
        return [(k, 1 / k) for k in (1, 3, 5, 7, 9) if k * f < 7000]

    def pulse25(f):
        return [(k, np.sin(np.pi * k * 0.25) / k / 0.7071) for k in range(1, 8) if k * f < 7000]

    for c, d, m in t['lead']:
        s = int(c * six * rate)
        seg = voice(hz(m), d * six, square, 0.004, 60.0, 0.30)
        y[s:s + len(seg)] += seg[:total - s]
    for c, d, m in t['bass']:
        s = int(c * six * rate)
        seg = voice(hz(m), min(max(d, 2), 3) * six * 0.85, square, 0.004, 0.5, 0.30)
        y[s:s + len(seg)] += seg[:total - s]
    for c, ms in t['chords']:
        for m in ms[:2]:
            s = int(c * six * rate)
            seg = voice(hz(m), min(1.5 * six, 0.2), pulse25, 0.03, 0.12, 0.15)
            y[s:s + len(seg)] += seg[:total - s]
    y = (y / max(1e-9, np.abs(y).max()) * 0.7 * 32767).astype(np.int16)
    import wave
    with wave.open(path, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(y.tobytes())


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('audio')
    ap.add_argument('--json')
    ap.add_argument('--header')
    ap.add_argument('--preview')
    ap.add_argument('--speed', type=float, default=1.0)
    a = ap.parse_args()
    S = stft(load(a.audio))
    bpm, ph = grid(S)
    t = clean(transcribe(S, bpm, ph))
    t['lead'] = legato(t['lead'])
    print(f"key {t['key']}, {t['bpm']:.2f} bpm, {t['cells']} sixteenths, lead {len(t['lead'])}, "
          f"bass {len(t['bass'])}, chord hits {len(t['chords'])}", file=sys.stderr)
    if a.json:
        json.dump(t, open(a.json, 'w'))
    if a.header:
        import os
        header(t, a.header, os.path.basename(a.audio))
    if a.preview:
        preview(t, a.preview, a.speed)


if __name__ == '__main__':
    main()
