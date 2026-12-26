"""Many short tagged tracks for library-size tests."""
import struct
from pathlib import Path

import fixture_signals
from fixture_probe import run

MAX_TRACKS = 20000
ARTISTS = 20
ALBUMS = 40
GENRES = ("Rock", "Pop", "Jazz", "Classical", "Electronic", "Folk", "Hip-Hop", "Blues")
FIRST_YEAR = 1980
TRACKS_PER_FOLDER = 100


def _id3v2(frames: "dict[str, str]") -> bytes:
    """An ID3v2.3 tag with Latin-1 text frames."""
    body = b"".join(
        struct.pack(">4sIH", name.encode(), len(text) + 1, 0) + b"\0" + text.encode("latin-1")
        for name, text in frames.items())
    syncsafe = bytes((len(body) >> shift) & 0x7F for shift in (21, 14, 7, 0))
    return b"ID3\x03\x00\x00" + syncsafe + body


def _track_tags(index: int) -> "dict[str, str]":
    # An album always has the same artist because ALBUMS is a multiple of
    # ARTISTS, and any 20 tracks in a row cover all the artists.
    album = index % ALBUMS
    return {"TIT2": f"Song {index + 1}",
            "TPE1": f"Artist {album % ARTISTS + 1}",
            "TALB": f"Album {album + 1}",
            "TRCK": str(index // ALBUMS + 1),
            "TCON": GENRES[album % len(GENRES)],
            "TYER": str(FIRST_YEAR + album)}


def write_library(out: Path, count: int, work: Path) -> None:
    """Writes <out>/lib/NNN/tNNNNN.mp3; the tracks differ only in their tags."""
    source = work / "library.wav"
    fixture_signals.write_wav(
        source, fixture_signals.tone((1000, 1000), 44100, 16, 44100), 44100, 16)
    encoded = work / "library.mp3"
    run(["lame", "--quiet", "--cbr", "-b", "64", str(source), str(encoded)])
    audio = encoded.read_bytes()
    for index in range(count):
        folder = out / "lib" / f"{index // TRACKS_PER_FOLDER:03d}"
        if index % TRACKS_PER_FOLDER == 0:
            folder.mkdir(parents=True, exist_ok=True)
        (folder / f"t{index:05d}.mp3").write_bytes(_id3v2(_track_tags(index)) + audio)
