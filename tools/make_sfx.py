"""Generate OrbDuel's built-in 8-bit SFX (CC0, self-made, stdlib only).

    python tools/make_sfx.py [--out content/audio/orbduel]

Writes mono 16-bit 44.1 kHz PCM WAV, which SDL_LoadWAV can load as-is.
Every sound is a deterministic function of its name, so re-runs are stable.
"""
from __future__ import annotations

import argparse
import math
import os
import random
import wave

RATE = 44100


def _env(i: int, n: int, decay: float, attack: int = 60) -> float:
    """Linear attack, exponential decay."""
    if i < attack:
        return i / attack
    return math.exp(-decay * (i - attack) / max(n - attack, 1))


def _square(phase: float) -> float:
    return 1.0 if (phase % 1.0) < 0.5 else -1.0


def _saw(phase: float) -> float:
    return 2.0 * (phase % 1.0) - 1.0


def _sweep(f0: float, f1: float, n: int, decay: float, shape: str = "square") -> list[float]:
    out, phase = [], 0.0
    for i in range(n):
        t = i / max(n - 1, 1)
        freq = f0 + (f1 - f0) * t
        phase += freq / RATE
        tone = _square(phase) if shape == "square" else _saw(phase)
        out.append(tone * _env(i, n, decay))
    return out


def _noise(n: int, decay: float, seed: int, lowpass: float = 0.35) -> list[float]:
    rnd = random.Random(seed)
    out, prev = [], 0.0
    for i in range(n):
        white = rnd.uniform(-1.0, 1.0)
        prev = prev + lowpass * (white - prev)
        out.append(prev * _env(i, n, decay))
    return out


def _mix(*tracks: list[float]) -> list[float]:
    n = max(len(t) for t in tracks)
    return [sum(t[i] if i < len(t) else 0.0 for t in tracks) for i in range(n)]


def _seq(notes: list[tuple[float, float]], shape: str = "square", decay: float = 6.0) -> list[float]:
    """notes = [(freq_hz, seconds), ...] played back to back."""
    out: list[float] = []
    for freq, secs in notes:
        out.extend(_sweep(freq, freq, int(RATE * secs), decay, shape))
    return out


def _normalize(samples: list[float], peak: float = 0.85) -> list[float]:
    top = max((abs(s) for s in samples), default=0.0)
    if top < 1e-6:
        return samples
    gain = peak / top
    return [s * gain for s in samples]


def build() -> dict[str, list[float]]:
    snd: dict[str, list[float]] = {}

    # combat
    snd["hit_light"] = _normalize(_mix(
        _noise(int(RATE * 0.07), 42, 11, 0.55),
        _sweep(420, 180, int(RATE * 0.07), 30),
    ))
    snd["hit_heavy"] = _normalize(_mix(
        _noise(int(RATE * 0.16), 24, 23, 0.45),
        _sweep(240, 70, int(RATE * 0.16), 16),
        _sweep(90, 45, int(RATE * 0.16), 8, "saw"),
    ))
    snd["wall_bounce"] = _normalize(_mix(
        _noise(int(RATE * 0.05), 60, 31, 0.7),
        _sweep(900, 520, int(RATE * 0.05), 45),
    ))
    snd["ko"] = _normalize(_mix(
        _noise(int(RATE * 0.35), 12, 47, 0.3),
        _sweep(300, 40, int(RATE * 0.35), 7, "saw"),
    ), 0.9)

    # round flow
    snd["round_start"] = _normalize(_seq([(392, 0.09), (523, 0.09), (659, 0.16)], "square", 5))
    snd["round_win"] = _normalize(_seq([(523, 0.10), (659, 0.10), (784, 0.10), (1047, 0.26)], "square", 4))
    snd["round_lose"] = _normalize(_seq([(392, 0.12), (330, 0.12), (262, 0.30)], "saw", 5))
    snd["sudden_death"] = _normalize(_mix(
        _seq([(880, 0.08), (660, 0.08), (880, 0.08), (660, 0.08)], "square", 6),
        _noise(int(RATE * 0.32), 10, 59, 0.2),
    ))

    # UI
    snd["ui_click"] = _normalize(_sweep(1200, 900, int(RATE * 0.035), 55))
    snd["ui_hover"] = _normalize(_sweep(700, 700, int(RATE * 0.02), 70))
    snd["ui_deny"] = _normalize(_seq([(180, 0.07), (140, 0.09)], "square", 30))

    # match feedback
    snd["heal"] = _normalize(_seq([(523, 0.06), (784, 0.06), (1047, 0.12)], "saw", 6))
    snd["shield"] = _normalize(_mix(
        _sweep(300, 1100, int(RATE * 0.18), 12),
        _noise(int(RATE * 0.18), 18, 71, 0.2),
    ))
    snd["charge"] = _normalize(_sweep(160, 900, int(RATE * 0.30), 4, "saw"), 0.75)

    return snd


# ---------------------------------------------------------------------------
# 背景音乐：两段可无缝循环的 chiptune（自制 CC0）
#
# 为什么不直接买 / 下载曲子：Kenney 的 music-jingles 全是 1~2 秒的短 jingle，
# 没有能无缝循环的曲子；引擎里只认 WAV，合成的曲子是自己写的、确定性的、
# 体积和许可证都可控（见 docs/DECISIONS.md ADR-041）。
#
# 无缝的做法：每个音符的包络都精确衰减到 0，等于总时长 = 整数小节，
# 所以首尾样本都是 0，Mix 的 loop 接回去听不出接缝。
# ---------------------------------------------------------------------------
MUSIC_RATE = 22050          # 芯片音乐不需要 44.1k；体积减半，Mix 解码时会重采样

_SEMITONE = {"C": 0, "C#": 1, "D": 2, "D#": 3, "E": 4, "F": 5,
             "F#": 6, "G": 7, "G#": 8, "A": 9, "A#": 10, "B": 11}


def _hz(name: str, octave: int) -> float:
    """A4 = 440；name 形如 "A" / "C#"，octave 是科学音高记号里的八度。"""
    semis = _SEMITONE[name] + (octave - 4) * 12 - 9
    return 440.0 * (2.0 ** (semis / 12.0))


def _chip(shape: str, freq: float, secs: float, gain: float,
          duty: float = 0.5, attack: float = 0.012, decay: float = 3.0) -> list[float]:
    """一个音符。包络线性起音 + 幂衰减，末尾正好到 0（循环接缝的关键）。"""
    n = int(MUSIC_RATE * secs)
    if n <= 0:
        return []
    atk = min(max(attack, 1e-4), secs * 0.5) / secs
    out = []
    phase = 0.0
    for i in range(n):
        phase += freq / MUSIC_RATE
        frac = phase % 1.0
        if shape == "pulse":
            wave = 1.0 if frac < duty else -1.0
        elif shape == "tri":
            wave = 4.0 * abs(frac - 0.5) - 1.0
        else:  # saw
            wave = 2.0 * frac - 1.0
        t = i / max(n - 1, 1)
        env = t / atk if t < atk else (1.0 - (t - atk) / (1.0 - atk)) ** decay
        out.append(wave * env * gain)
    return out


def _chip_noise(secs: float, gain: float, seed: int) -> list[float]:
    rnd = random.Random(seed)
    n = int(MUSIC_RATE * secs)
    out, prev = [], 0.0
    for i in range(n):
        prev += 0.75 * (rnd.uniform(-1.0, 1.0) - prev)
        t = i / max(n - 1, 1)
        out.append(prev * gain * (1.0 - t) ** 3)
    return out


def _kick(secs: float, gain: float) -> list[float]:
    n = int(MUSIC_RATE * secs)
    out, phase = [], 0.0
    for i in range(n):
        t = i / max(n - 1, 1)
        freq = 130.0 - 85.0 * t
        phase += freq / MUSIC_RATE
        out.append(math.sin(2.0 * math.pi * phase) * gain * (1.0 - t) ** 2)
    return out


def _place(buf: list[float], start: float, note: list[float]) -> None:
    i0 = int(start * MUSIC_RATE)
    for k, sample in enumerate(note):
        j = i0 + k
        if j < len(buf):
            buf[j] += sample


def _chord(name: str) -> list[tuple[str, int]]:
    """三和弦（根 / 三 / 五），只给 BGM 用，够听出走向就行。"""
    if name == "Am":
        return [("A", 3), ("C", 4), ("E", 4)]
    if name == "F":
        return [("F", 3), ("A", 3), ("C", 4)]
    if name == "C":
        return [("C", 4), ("E", 4), ("G", 4)]
    if name == "G":
        return [("G", 3), ("B", 3), ("D", 4)]
    if name == "Dm":
        return [("D", 3), ("F", 3), ("A", 3)]
    if name == "Bb":
        return [("A#", 2), ("D", 3), ("F", 3)]
    raise KeyError(name)


def _music(tempo: float, bars: list[str], mood: str) -> list[float]:
    """按小节铺一首循环曲：低音 + 和弦垫 + 琶音（+ 战斗曲的鼓）。"""
    bar = 4.0 * 60.0 / tempo
    total = bar * len(bars)
    buf = [0.0] * int(total * MUSIC_RATE)
    fight = mood == "match"

    for b, chord_name in enumerate(bars):
        t0 = b * bar
        root, third, fifth = _chord(chord_name)

        # 低音：两个八分（战斗曲）或两个四分（菜单曲），根音低一个八度
        bass_hits = [0.0, bar * 0.5] if fight else [0.0, bar * 0.5]
        for offset in bass_hits:
            note = _chip("pulse", _hz(root[0], root[1] - 1), bar * (0.45 if fight else 0.45),
                         0.42 if fight else 0.30, duty=0.5, decay=2.0)
            _place(buf, t0 + offset, note)

        # 和弦垫：整小节长音，三角波，音量压得很低
        for note_name, octave in (root, third, fifth):
            _place(buf, t0, _chip("tri", _hz(note_name, octave), bar * 0.98, 0.055,
                                  attack=0.12, decay=1.2))

        # 琶音：八分音符（战斗曲更密，用 16 分的一半），带一次回声
        steps = 8
        order = [root, fifth, third, fifth, root, fifth, third, fifth]
        if fight:
            order = [root, fifth, root, third, fifth, root, third, fifth]
        for k in range(steps):
            note_name, octave = order[k]
            at = t0 + bar * k / steps
            tone = _chip("pulse", _hz(note_name, octave + 1), bar / steps * 0.9,
                         0.14 if fight else 0.11, duty=0.25, decay=2.5)
            _place(buf, at, tone)
            echo = _chip("pulse", _hz(note_name, octave + 1), bar / steps * 0.9,
                         0.05 if fight else 0.045, duty=0.25, decay=3.0)
            _place(buf, at + bar / steps * 0.5, echo)

        if fight:
            for beat in range(4):
                _place(buf, t0 + bar * beat / 4.0, _kick(0.12, 0.55))
                _place(buf, t0 + bar * beat / 4.0 + bar / 8.0, _chip_noise(0.035, 0.10, 400 + b * 8 + beat))
            for half in range(8):
                _place(buf, t0 + bar * half / 8.0, _chip_noise(0.02, 0.05, 900 + b * 8 + half))
    return _normalize(buf, 0.55)


def build_music() -> dict[str, list[float]]:
    music: dict[str, list[float]] = {}
    # 菜单：慢、空、留白多；8 小节 A 小调 i-i-VI-VI-III-III-VII-VII
    music["bgm_menu"] = _music(96.0, ["Am", "Am", "F", "F", "C", "C", "G", "G"], "menu")
    # 对局：快、有鼓点；8 小节 D 小调 i-i-VI-VI-III-III-VII-VII
    music["bgm_match"] = _music(132.0, ["Dm", "Dm", "Bb", "Bb", "F", "F", "C", "C"], "match")
    return music


def write_wav(path: str, samples: list[float], rate: int = RATE) -> None:
    payload = b"".join(
        int(max(-1.0, min(1.0, s)) * 32767).to_bytes(2, "little", signed=True) for s in samples
    )
    with wave.open(path, "wb") as fh:
        fh.setnchannels(1)
        fh.setsampwidth(2)
        fh.setframerate(rate)
        fh.writeframes(payload)


def main() -> None:
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(here, "content", "audio", "orbduel"))
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    for name, samples in build().items():
        path = os.path.join(args.out, name + ".wav")
        write_wav(path, samples)
        print(f"{name:14s} {len(samples)/RATE:5.3f}s  {os.path.getsize(path)//1024:3d} KB")

    # 循环曲单独放 bgm/：它们要 loop，和一次性音效不是一类东西
    bgm_dir = os.path.join(args.out, "bgm")
    os.makedirs(bgm_dir, exist_ok=True)
    for name, samples in build_music().items():
        path = os.path.join(bgm_dir, name + ".wav")
        write_wav(path, samples, MUSIC_RATE)
        edge = max(abs(samples[0]), abs(samples[-1]))
        print(f"{name:14s} {len(samples)/MUSIC_RATE:5.2f}s  {os.path.getsize(path)//1024:4d} KB"
              f"  loop-edge={edge:.4f}")


if __name__ == "__main__":
    main()
