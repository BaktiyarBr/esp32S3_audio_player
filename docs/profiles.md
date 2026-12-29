# Headphone detect, gain and EQ profiles

## Gain

The player measures the load of the headphones when they are plugged in and
picks the gain from it.

| Measured impedance | Gain | Full scale |
|---|---|---|
| below 32 ohm | `low` | 0.5 Vrms |
| 32 to 150 ohm | `mid` | 1 Vrms |
| above 150 ohm | `high` | 1.41 Vrms |

- The measurement is made twice. If either fails, or the two differ by more than
  15 % or 2 ohm, the gain is `low` and nothing is retried (`hp measure` repeats
  it). Values outside 8 to 1200 ohm count as a failure.
- After a plug-in the volume is lowered to the safe start level (-30 dB) if it
  is higher. The setting `start_vol` (0 to 30, default 30 = -30 dB) can only
  make that level quieter.
- Playback is paused while the plug is checked (about 4 s) and goes on
  afterwards. Unplugging pauses it; it then waits for play.
- The setting `gain_auto` (settings menu: `Auto gain`, default on) turns this
  off. Picking a `gain` by hand also turns it off. Switching it off keeps the
  gain it had picked.
- While `Auto gain` is on, `gain` shows the gain in use, so a step from there
  starts from what you hear.
- Switching `Auto gain` on may replace or remove the profile in use. If that
  takes preamp attenuation away, the volume is lowered to the safe start level
  first.

## Waking from power saving

After 30 s paused the DAC is powered down. With headphones in it stays in a
standby in which it only watches the jack (about 0.6 mW by the datasheet);
without them its supply is switched off.

- Headphones left in: sound starts as fast as ever, at the same gain and volume.
- Headphones pulled out meanwhile, changed, or put in while the DAC was off:
  they are measured before the first sound, which takes about 4 s, and start
  at the safe level.
- A jack left empty: playback starts, gain `low`.

Nothing that has started is interrupted by a wake. `gain` is `low` if the check
fails.

After every power-up of the DAC, nothing louder than gain `low` at -30 dB
reaches it until the plug in the jack has been measured or is known to be the
one that was. If the check takes longer than 8 s, or nothing is plugged in, the
sound stays there, whatever volume is shown, until headphones are measured
(plug them in, or `hp measure`) or the DAC has been powered down again.

## Profiles file

`/sdcard/.aka/profiles.json`:

```json
{"profiles": [
  {"name": "HD 600", "impedance": [200, 400], "gain": "high", "preamp": -6.2,
   "bands": [
     {"freq": 105, "gain": 5.5, "q": 0.7},
     {"freq": 2400, "gain": -2.1, "q": 1.4}]}
]}
```

| Field | Meaning |
|---|---|
| `name` | Required, at most 63 bytes. |
| `impedance` | Optional `[min, max]` in ohm. A profile without it is never picked by itself. |
| `gain` | Optional `low`, `mid` or `high`. It replaces the gain from the table above while `Auto gain` is on and the measured impedance is inside `impedance`. |
| `preamp` | Optional global gain in dB, applied before the equaliser. -24 to +12; values beyond are clamped, above 100 rejected. Only 0 dB and below is applied: a preamp that boosts is ignored with a warning, so that it can never make the headphones louder than intended. |
| `bands` | Optional parametric equaliser, at most 10 peaking filters: `freq` in Hz (20 to 20000), `gain` in dB (-12 to +12), `q` (0.3 to 4, default 1). Values outside are clamped. More than 10: the first 10 are used, with a warning. |

The list holds 32 profiles and the file at most 64 KB. A profile with nonsense
values (a `q` of 0, huge numbers) is left out with a warning. A file that is not
valid JSON is rejected as a whole: it is not written over, and headphones
plugged in while it is there get gain `low`.

Importing rewrites the file, so fields other than the ones above are not kept.
While the file holds a profile that was left out or cut short (bad values, more
than 10 bands, more than 32 profiles, two of one name), importing is refused.

## DSD files

DSD plays bit-perfect, so the equaliser and a profile's bands do not act on it.
The profile's preamp does: the DAC turns DSD down by the same amount, so that a
DSD file does not come out louder than the music around it.

## Which profile is used

With `Auto gain` on, plugging in picks the first profile whose `impedance` range
holds the measured value. A profile chosen with `profile use` while headphones in
its range are plugged in is preferred the next time. If none matches, a profile
that has a range is taken out; one without a range stays.

The profile's bands become the `Custom` preset of the equaliser, and the user's
own equaliser comes back with `profile off`. A preset picked or the equaliser
switched off while a profile is on is kept as the user's own. Bands moved while
a profile is on are not: they belong with the profile's preamp and are dropped
with it. The profile's preamp stays until `profile off` or another profile, so that changing
the equaliser never makes the sound louder.

## Importing AutoEq files

A `ParametricEQ.txt` from AutoEq looks like this:

```
Preamp: -6.2 dB
Filter 1: ON PK Fc 105 Hz Gain 5.5 dB Q 0.70
Filter 2: ON PK Fc 2400 Hz Gain -2.1 dB Q 1.40
```

Copy it to the card (by hand or with the file page of the web UI) and import it:

- `profile import <path>` imports one file.
- `profile import`, or the menu item `Import profiles`, imports every `.txt` in
  `/sdcard/.aka/profiles/`.

The profile is named after the file. Importing a name again replaces its bands
and preamp and keeps its `impedance` and `gain`. To have an imported profile
picked by itself, add an `impedance` range to it in `profiles.json`.

`Preamp` and `Filter` lines are read. Filters that are `OFF` are ignored, and
filters that are not peaking (`LSC`, `HSC`) are skipped with a warning, because
the equaliser has none: use AutoEq's peaking-only output for an exact match.

## Console commands

| Command | Does |
|---|---|
| `hp status` | `hp: present=<0\|1> ohm=<n> gain=<low\|mid\|high>` |
| `hp measure` | measures again |
| `profile list` | the profiles; `*` marks the one in use |
| `profile use <name>` | puts a profile in force |
| `profile off` | back to the user's own equaliser |
| `profile import [<path>]` | imports AutoEq files |
