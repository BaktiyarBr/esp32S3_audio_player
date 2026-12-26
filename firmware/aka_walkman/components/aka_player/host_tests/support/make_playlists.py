"""Writes the fixture pack's playlists and CUE sheet, with empty files for the
tracks they name. Usage: make_playlists.py <folder>"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "tools"))

import fixture_pack  # noqa: E402

TRACKS = ("flac_44100_16.flac", "mp3_44100.mp3", "wav_44100_16.wav",
          fixture_pack.UNICODE_NAME)


def main(root: Path) -> None:
    folders = fixture_pack.Folders(root / "pack", root / "work")
    (folders.out / "test").mkdir(parents=True, exist_ok=True)
    folders.work.mkdir(parents=True, exist_ok=True)
    for name in TRACKS:
        (folders.out / "test" / name).touch()
    fixture_pack.build_playlists(folders)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
