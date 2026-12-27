# 052: Developer tooling, CI file and GPL compliance

**Status:** ready

## Summary
Formatting and static-analysis config, a CI workflow file, pinned dependencies, licence notices for the GPL-3.0 firmware, a docs index and a browser-flash manifest.

## Why
Keeps the project buildable by others and compliant with the licences it now carries.

## User stories
- As a contributor, I want one command to build and test and clear licence notes.

## Functional requirements
- **FR-1**: `.clang-format` (project style) and `.clang-tidy` (bugprone, performance subset) at `firmware/aka_walkman/`; `tools/format_check.sh` exits 1 when a file in `main/` or `components/aka_*` is not formatted.
- **FR-2**: `.github/workflows/firmware.yml` builds with the `espressif/idf:v6.1` container and runs the host tests on every push and pull request; the workflow is only a file here (the commands in it work locally and no push is made).
- **FR-3**: `firmware/aka_walkman/dependencies.lock` is committed and managed components are pinned; `docs/building.md` lists exact steps (ESP-IDF v6.1, export, build, flash, host tests).
- **FR-4**: `THIRD-PARTY-NOTICES.md` lists every third-party component with name, version or commit, licence and link (starting with ESP-IDF, airplay-esp32, decoders, TinyUSB, Unity); `tools/check_licenses.py` fails when a component directory has no entry or its licence is not GPL-3.0 compatible (allow-list in the script) or when `esp_audio_codec` appears in `dependencies.lock`.
- **FR-5**: `docs/licensing.md` explains that the firmware is GPL-3.0 because of the reused AirPlay component, what that means for sharing source, that the closed `esp_audio_codec` is not used and must not be added, and the CC BY-NC-SA terms of the reference oshwhub board (not used in this repo).
- **FR-6**: `docs/index.md` links every Markdown document in `docs/`; a `web-flash/manifest.json` and `web-flash/index.html` (esp-web-tools) let a browser flash the merged image.

## Non-functional requirements
- None

## Edge cases & error handling
- New component without a notice entry: `check_licenses.py` fails with its name.
- Format check on a file with CRLF: reported.

## Out of scope
- Publishing (pushing, hosting)
- Hardware licence files for the PCB

## Affected areas
- `firmware/aka_walkman/.clang-format`: style file
- `firmware/aka_walkman/.clang-tidy`: check list
- `.github/workflows/firmware.yml`: CI workflow
- `THIRD-PARTY-NOTICES.md`: licence notices
- `docs/licensing.md`: licence guide
- `docs/building.md`: build guide
- `docs/index.md`: list of documents
- `web-flash/`: manifest and page

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every `components/aka_*/` source file except through the formatter run (formatting changes only, in one commit)

## Dependencies
- 001-051 (034 was removed) and 053: this ticket reformats every component and lists every library, so it runs last

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Formatting touches only whitespace; no push is performed
