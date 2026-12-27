# 053: Hidden animation behind the Konami code

**Status:** ready

## Summary
An easter egg: the Konami code, entered on the About screen, plays a looping black and white animation over the whole display. The animation can be made from any GIF.

## Why
Fun. Asked for by the user.

## Start here
The code is already written on the branch `easter-egg-bad-apple` (commit f42c9df). In your own worktree, first run `git merge easter-egg-bad-apple` and go on from there; do not build it again from scratch. Its host tests for the animation, settings and UI passed. It has never been compiled for the ESP32-S3 or run on the board, and FR-6 is not written yet.

## User stories
- As the owner, I want a secret key sequence that plays an animation, so that I can show it to friends.
- As someone who builds the player, I want to put my own GIF there.

## Functional requirements
- **FR-1**: On the screen `settings_about` (Settings > About) this sequence opens the screen `animation`: knob two notches one way, two notches the other way, MX2, MX3, MX2, MX3, MX1, knob push. Either knob direction may come first. Extra notches in the same direction are forgiven; any other mistake starts over. Leaving About forgets what was entered.
- **FR-2**: `animation` shows full-screen 84 x 48, 1-bit frames at 10 frames a second, in a loop, starting at the first frame.
- **FR-3**: A press of MX1, MX2, MX3 or SRC, a knob push or a knob notch goes back to About. A short press of MX4 goes back exactly one screen.
- **FR-4**: The repository holds only a small original animation, a bouncing ball. If `components/screens/aka_screen_animation/local/animation.1bpp` exists at configure time, the build uses it instead. Git ignores `local/`.
- **FR-5**: `tools/convert_gif.py in.gif ../local/animation.1bpp` makes that file from any GIF: cropped to fill 84 x 48, dark pixels on, resampled to 10 frames a second.
- **FR-6**: `README.md` gets a short section: how to use your own GIF (convert, `idf.py reconfigure`, build, about 5.3 KB for each second), with Bad Apple named as an example of a GIF that suits the display. Leave a marked place for a picture of it playing, which the user adds. Do not give the key sequence away there; say only that it is hidden.
- **FR-7**: `CONFIG_AKA_HIDDEN_ANIMATION` (default y) drops the screen and its frames from the image. The sequence then does nothing.

## Non-functional requirements
- Playing the animation causes no audio underruns.

## Edge cases & error handling
- Popups and toasts appear over the animation as over any screen.
- The screen is not in the build: the sequence does nothing and logs no error.

## Out of scope
- Sound with the animation; more than one animation; loading one from the SD card

## Affected areas
- `firmware/aka_walkman/components/screens/aka_screen_animation/`: new screen component
- `firmware/aka_walkman/components/screens/aka_screen_settings/`: `aka_konami.*`, the About screen's key handler, tests
- `firmware/aka_walkman/components/aka_ui/`: `aka_ui_now_ms` and `aka_ui_redraw_in` move from `aka_ui_priv.h` to `aka_ui_widgets.h`
- `firmware/aka_walkman/tests/golden/animation_first.txt`, `.gitignore`, `README.md`

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/`: owned by other tickets
- `bad-apple.gif` in the main checkout: the user's own file. Never commit it or frames made from it.

## Dependencies
- 022 (UI framework)
- 025 (settings menu, About screen)

## Decisions made
- **Agreed with the user**: Konami code as the trigger; picture cropped to fill the display; the feature takes any GIF, and Bad Apple is only the README's example
- **Decided by the ticket writer**: About, because it uses no other key than MX4, so the sequence cannot skip tracks or change the volume; the built-in animation is original, so that no third-party frames are under this repository's licence; runs before 052, which reformats every component
