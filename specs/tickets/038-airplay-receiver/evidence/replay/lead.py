import sys
rows = [l.split(",") for l in open(sys.argv[1]).read().split()]
sync = [(float(r[1]), int(r[2]), float(r[3]), int(r[4])) for r in rows if r[0] == "sync"]
audio = [(float(r[1]), int(r[2])) for r in rows if r[0] == "audio"]
t0 = float(rows[0][1]) if rows[0][0] == "start" else None
start = [float(r[1]) for r in rows if r[0] == "start"][0]
reset = sync[0][2]
print("open->reset %.2f s, reset->first audio %.3f s, sync packets %d, audio packets %d" % (reset - start, audio[0][0] - reset, len(sync), len(audio)))
for at in (0, 1, 5, 10, 20, 40):
    hit = [a for a in audio if a[0] - audio[0][0] >= at]
    if not hit: break
    t, rtp = hit[0]
    s = [s for s in sync if s[0] <= t][-1]
    play = s[2] + (rtp - s[1]) / 44100   # NTP time the sync packet gives this frame
    print("  t+%2d s: frame's play time is %+.3f s from its arrival" % (at, play - t))
