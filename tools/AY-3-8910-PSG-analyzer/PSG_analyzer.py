#!/usr/bin/env python3
"""
AY-3-8910 ".PSG" file analyzer

Format:
  - Optional 16-byte header:  'P','S','G',0x1A + 12 padding bytes
  - Stream of [reg][val] pairs; per-frame terminator is one of:
        0xFF        : end of frame
        0xFE [n]    : end of frame, then n*4 frames of "hold" (no new writes)
        0xFD        : end of music  (loop point)
  - Register numbers 0..13 are valid (R14/R15 are the I/O ports).

Interpreting elapsed time:
  *  (0xFF) EOI  -> 1 elapsed frame
  *  (0xFE) MULTI -> 1 + n*4 elapsed frames
  *  (0xFD) EOM  -> 1 elapsed frame

AY mixer R7: bit = 0 means the source (tone/noise) is *enabled*.

Usage:
    python psg_analyze.py                      # default: FILE1.PSG
    python psg_analyze.py SONG.PSG
    python psg_analyze.py *.psg
    python psg_analyze.py somedir/             # every *.psg in dir
"""

import sys
import os
import glob
from collections import Counter, defaultdict

# ----------------------------------------------------------------- constants
PSG_EOI   = 0xFF
PSG_MULTI = 0xFE
PSG_EOM   = 0xFD
PSG_HEADER_SIZE = 16
FRAME_RATE = 50.0          # Hz
AY_CLOCK   = 1773447       # Hz (ZX Spectrum)

REG_NAMES = [
    "A tone lo", "A tone hi",
    "B tone lo", "B tone hi",
    "C tone lo", "C tone hi",
    "Noise per",
    "Mixer ctrl",
    "A volume", "B volume", "C volume",
    "Env lo",   "Env hi",
    "Env shape",
]

CHANNELS = ('A', 'B', 'C')


# ----------------------------------------------------------------- parsing
def parse_psg(data):
    """Walk the byte stream and return a dict of raw stats."""
    header = len(data) >= PSG_HEADER_SIZE and data[:4] == b'PSG\x1a'
    start  = PSG_HEADER_SIZE if header else 0
    payload = data[start:]
    n = len(payload)

    frames          = []
    reg_counter     = Counter()
    reg_values      = defaultdict(list)
    mixer_values    = Counter()
    env_shapes      = Counter()
    reg_oor         = Counter()      # writes to registers >= 14
    anomalies       = []
    loop_point      = None

    pos = 0
    while pos < n:
        frame_start = pos
        writes      = []
        eoi_type    = None
        skip        = 0

        while pos < n:
            b = payload[pos]

            if b == PSG_EOI:
                eoi_type = 'EOI'
                pos += 1
                break

            if b == PSG_MULTI:
                eoi_type = 'MULTI'
                if pos + 1 < n:
                    skip = payload[pos + 1] * 4
                    pos += 2
                else:
                    anomalies.append(
                        f"truncated MULTI-EOI at file offset {start + frame_start}")
                    pos += 1
                break

            if b == PSG_EOM:
                eoi_type = 'EOM'
                if loop_point is None:
                    loop_point = len(frames)
                pos += 1
                break

            # register write
            if pos + 1 < n:
                reg, val = payload[pos], payload[pos + 1]
                writes.append((reg, val))
                if reg < 14:
                    reg_counter[reg] += 1
                    reg_values[reg].append(val)
                    if reg == 7:
                        mixer_values[val] += 1
                    elif reg == 13:
                        env_shapes[val] += 1
                else:
                    reg_oor[reg] += 1
                pos += 2
            else:
                anomalies.append(
                    f"truncated register write at file offset {start + frame_start}")
                pos += 1
                break

        if eoi_type is None:
            break

        frames.append({
            'offset':   frame_start,
            'bytes':    pos - frame_start,
            'writes':   writes,
            'eoi_type': eoi_type,
            'skip':     skip,
        })

    return {
        'header':      header,
        'start':       start,
        'file_size':   len(data),
        'payload_size': len(payload),
        'frames':      frames,
        'reg_counter': reg_counter,
        'reg_values':  dict(reg_values),
        'mixer_values': mixer_values,
        'env_shapes':  env_shapes,
        'reg_oor':     reg_oor,
        'anomalies':   anomalies,
        'loop_point':  loop_point,
    }


# ----------------------------------------------------------------- helpers
def elapsed_frames(frames):
    return sum(1 + f['skip'] for f in frames)


def channel_activity(frames):
    """Track per-channel 'audible' frames, in 50 Hz ticks."""
    tone  = [0, 0, 0]
    vol   = [0, 0, 0]
    env   = [False, False, False]
    mixer = None                     # unknown until first R7 write

    ch_audible = [0, 0, 0]
    ch_tone    = [0, 0, 0]
    ch_noise   = [0, 0, 0]
    ch_env     = [0, 0, 0]

    for f in frames:
        for reg, val in f['writes']:
            if   reg == 0: tone[0] = (tone[0] & 0xF00) | val
            elif reg == 1: tone[0] = (tone[0] & 0x0FF) | ((val & 0x0F) << 8)
            elif reg == 2: tone[1] = (tone[1] & 0xF00) | val
            elif reg == 3: tone[1] = (tone[1] & 0x0FF) | ((val & 0x0F) << 8)
            elif reg == 4: tone[2] = (tone[2] & 0xF00) | val
            elif reg == 5: tone[2] = (tone[2] & 0x0FF) | ((val & 0x0F) << 8)
            elif reg == 7: mixer = val
            elif reg == 8:  vol[0] = val & 0x0F; env[0] = bool(val & 0x10)
            elif reg == 9:  vol[1] = val & 0x0F; env[1] = bool(val & 0x10)
            elif reg == 10: vol[2] = val & 0x0F; env[2] = bool(val & 0x10)

        elapsed = 1 + f['skip']

        for ch in range(3):
            if mixer is None:
                tone_en = noise_en = True
            else:
                tone_en  = not (mixer & (1 << ch))
                noise_en = not (mixer & (1 << (ch + 3)))

            on = (vol[ch] > 0) or env[ch]
            if on:
                if tone_en:            ch_tone[ch]  += elapsed
                if noise_en:           ch_noise[ch] += elapsed
                if env[ch]:            ch_env[ch]   += elapsed
                if tone_en or noise_en: ch_audible[ch] += elapsed

    return {
        'audible': ch_audible,
        'tone':    ch_tone,
        'noise':   ch_noise,
        'env':     ch_env,
    }


# ----------------------------------------------------------------- report
def print_analysis(s):
    frames = s['frames']
    fn = s.get('filename', '<file>')

    print("=" * 72)
    print(f"  PSG Analysis: {fn}")
    print("=" * 72)

    # file / header
    print(f"File size:   {s['file_size']} bytes")
    print(f"Header:      "
          f"{'yes (16-byte PSG 0x1A stripped)' if s['header'] else 'no'}")
    print(f"Payload:     {s['payload_size']} bytes (offset {s['start']})")
    print()

    elapsed   = elapsed_frames(frames)
    n_eoi     = sum(1 for f in frames if f['eoi_type'] == 'EOI')
    n_multi   = sum(1 for f in frames if f['eoi_type'] == 'MULTI')
    n_eom     = sum(1 for f in frames if f['eoi_type'] == 'EOM')
    tot_skip  = sum(f['skip'] for f in frames)

    print(f"Frame commands (raw):     {len(frames)}")
    print(f"Elapsed frames @ 50Hz:    {elapsed}"
          f"  ({elapsed / FRAME_RATE:.2f} s)")
    print(f"  EOI frames:             {n_eoi}")
    print(f"  MULTI-EOI frames:       {n_multi}"
          f"  (extra held/skipped: {tot_skip} frames)")
    print(f"  EOM markers:            {n_eom}")

    if s['loop_point'] is not None and s['loop_point'] < len(frames):
        lp = s['loop_point']
        lp_el = sum(1 + f['skip'] for f in frames[:lp])
        print(f"  Loop point:             frame #{lp} "
              f"(elapsed {lp_el}, {lp_el / FRAME_RATE:.2f} s)")
    print()

    # frame sizes (writes per frame)
    sizes = [len(f['writes']) for f in frames]
    if sizes:
        n_silent = sum(1 for x in sizes if x == 0)
        longest_silent = cur = 0
        for x in sizes:
            if x == 0:
                cur += 1
                longest_silent = max(longest_silent, cur)
            else:
                cur = 0

        print("Frame size (register writes per frame):")
        print(f"  Min:               {min(sizes)}")
        print(f"  Max:               {max(sizes)}")
        print(f"  Mean:              {sum(sizes) / len(sizes):.2f}")
        print(f"  Total writes:      {sum(sizes)}")
        print(f"  0-write frames:    {n_silent} "
              f"({100.0 * n_silent / len(frames):.1f}%)")
        print(f"  Longest 0-write run: {longest_silent} frames "
              f"({longest_silent / FRAME_RATE:.2f} s)")
        print()
        print("  Histogram (writes per frame):")
        hist  = Counter(sizes)
        maxc  = max(hist.values())
        for k in sorted(hist):
            bar = '#' * (int(50 * hist[k] / maxc) if maxc else 0)
            print(f"    {k:2d}: {hist[k]:6d}  {bar}")
        print()

    # byte consumption per frame
    frame_bytes = [f['bytes'] for f in frames]
    if frame_bytes:
        total_bytes = sum(frame_bytes)
        print("Stream bytes per frame command:")
        print(f"  Min:                {min(frame_bytes)}")
        print(f"  Max:                {max(frame_bytes)}")
        print(f"  Mean:               {total_bytes / len(frame_bytes):.2f}")
        print(f"  Total:              {total_bytes} bytes")
        print()
        print("  Histogram (bytes per frame command):")
        hist = Counter(frame_bytes)
        maxc = max(hist.values())
        for k in sorted(hist):
            bar = '#' * (int(50 * hist[k] / maxc) if maxc else 0)
            print(f"    {k:3d}: {hist[k]:6d}  {bar}")
        print()
        if elapsed:
            print("Playback byte rate (50 Hz):")
            print(f"  Avg per raw frame command:  "
                  f"{total_bytes / len(frames):.2f} bytes")
            print(f"  Avg per elapsed 50 Hz tick: "
                  f"{total_bytes / elapsed:.2f} bytes")
            print(f"  Effective stream rate:      "
                  f"{total_bytes * FRAME_RATE / elapsed:.1f} bytes/sec")
            print()

    # register activity
    rc = s['reg_counter']
    tot_rw = sum(rc.values())
    print(f"Register writes (total {tot_rw}):")
    for r in sorted(rc):
        name = REG_NAMES[r] if r < len(REG_NAMES) else f"Reg {r}"
        pct  = (100.0 * rc[r] / tot_rw) if tot_rw else 0.0
        print(f"  R{r:2d} {name:12s}: {rc[r]:8d}  ({pct:5.1f}%)")
    if s['reg_oor']:
        print("  Out-of-range writes (>=14):")
        for r, c in sorted(s['reg_oor'].items()):
            print(f"    R{r:3d}: {c}")
    print()

    # value ranges
    print("Register value ranges:")
    for r in sorted(s['reg_values']):
        v    = s['reg_values'][r]
        name = REG_NAMES[r] if r < len(REG_NAMES) else f"Reg {r}"
        print(f"  R{r:2d} {name:12s}: min={min(v):3d}  max={max(v):3d}"
              f"  unique={len(set(v))}")
    print()

    # mixer
    print("Mixer control (R7) values seen    [0 bit = enabled]:")
    if s['mixer_values']:
        for v, c in sorted(s['mixer_values'].items()):
            tone  = ''.join(CHANNELS[i] for i in range(3)
                            if not (v & (1 << i)))         or '-'
            noise = ''.join(CHANNELS[i] for i in range(3)
                            if not (v & (1 << (i + 3)))) or '-'
            print(f"  0x{v:02X} ({v:3d}): {c:6d} writes"
                  f"   tone={tone:3s}  noise={noise:3s}")
    else:
        print("  (never written)")
    print()

    # envelope
    print("Envelope shape (R13) values seen:")
    if s['env_shapes']:
        for v, c in sorted(s['env_shapes'].items()):
            print(f"  0x{v:02X} ({v:3d}): {c:6d} writes"
                  f"   cont={(v>>3)&1} att={(v>>2)&1}"
                  f" alt={(v>>1)&1} hold={v&1}")
    else:
        print("  (never written)")
    print()

    # channel activity
    ch = channel_activity(frames)
    print(f"Channel activity (elapsed = {elapsed} frames):")
    for i, name in enumerate(CHANNELS):
        a   = ch['audible'][i]
        pct = (100.0 * a / elapsed) if elapsed else 0.0
        print(f"  Ch {name}: audible {a:6d} ({pct:5.1f}%)"
              f"   tone={ch['tone'][i]:6d}"
              f"   noise={ch['noise'][i]:6d}"
              f"   env={ch['env'][i]:6d}")
    print()

    # anomalies
    if s['anomalies']:
        print("Anomalies:")
        for a in s['anomalies']:
            print(f"  - {a}")
        print()

    # notes
    print("Notes:")
    if elapsed:
        print(f"  Duration: {elapsed / FRAME_RATE:.2f} s "
              f"({elapsed} frames @ 50 Hz)")
    if s['loop_point'] is not None and elapsed:
        lp = s['loop_point']
        if lp < len(frames):
            pre  = sum(1 + f['skip'] for f in frames[:lp])
            post = elapsed - pre
            print(f"  Loop: {pre} frames intro, {post} frames body")
    if sizes and max(sizes) > 0:
        idx = sizes.index(max(sizes))
        print(f"  Busiest frame: #{idx} with {max(sizes)} writes")
    print()


def print_summary(all_stats):
    print("=" * 72)
    print("  MULTI-FILE SUMMARY")
    print("=" * 72)
    print(f"{'File':<28} {'Size':>8} {'Frames':>8} {'Time':>9}"
          f" {'RegWr':>8} {'B/s':>7} {'Loop':>6}")
    print("-" * 79)
    for s in all_stats:
        frames = s['frames']
        el     = elapsed_frames(frames)
        nw     = sum(len(f['writes']) for f in frames)
        nb     = sum(f['bytes'] for f in frames)
        bps    = (nb * FRAME_RATE / el) if el else 0.0
        loop   = str(s['loop_point']) if s['loop_point'] is not None else '-'
        print(f"{s['filename']:<28} {s['file_size']:>8} {el:>8}"
              f" {el / FRAME_RATE:>8.2f}s {nw:>8} {bps:>7.1f} {loop:>6}")
    print()

    els = [elapsed_frames(s['frames']) for s in all_stats]
    if els:
        print(f"Frames: min={min(els)} max={max(els)} "
              f"total={sum(els)} mean={sum(els)/len(els):.1f}")
        print(f"Time  : min={min(els)/FRAME_RATE:.2f}s "
              f"max={max(els)/FRAME_RATE:.2f}s "
              f"total={sum(els)/FRAME_RATE:.2f}s")


# ----------------------------------------------------------------- main
def main():
    args = sys.argv[1:] if len(sys.argv) > 1 else ["c:/temp/cybernoid1.PSG"]

    files = []
    for a in args:
        if os.path.isdir(a):
            for f in sorted(os.listdir(a)):
                if f.lower().endswith('.psg'):
                    files.append(os.path.join(a, f))
        elif any(c in a for c in '*?['):
            files.extend(sorted(glob.glob(a)))
        else:
            files.append(a)
    if not files:
        files = ["FILE1.PSG"]

    all_stats = []
    for fn in files:
        if not os.path.exists(fn):
            print(f"Warning: not found: {fn}", file=sys.stderr)
            continue
        with open(fn, 'rb') as fh:
            data = fh.read()
        s = parse_psg(data)
        s['filename'] = fn
        all_stats.append(s)
        print_analysis(s)

    if len(all_stats) > 1:
        print_summary(all_stats)


if __name__ == '__main__':
    main()