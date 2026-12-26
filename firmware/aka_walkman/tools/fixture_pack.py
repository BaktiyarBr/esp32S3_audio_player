"""The files of the SD fixture pack and how each one is made."""
import shutil
import sys
from pathlib import Path
from typing import NamedTuple

import fixture_dsd
import fixture_signals
from fixture_probe import ToolError, run

TWO_TONE = (1000, 1500)
ONE_TONE = (1000, 1000)
SHORT_S = 10
MAIN_S = 120
LONG_S = 70
GAPLESS_SPLIT = 441000
ALBUM_TONES = ((500, 600), (1000, 1200), (2000, 2400))
DSD64_HZ = 2822400
DSD128_HZ = 5644800
DSD_TONE_HZ = 1000
LRC_LINES = 60
LRC_STEP_S = 2
TRUNCATE_PERCENT = 40
NAME_MAX_BYTES = 255
UNICODE_NAME = "名前_ünï_ñ.flac"
LONG_NAME = "long_" + "x" * (NAME_MAX_BYTES - len("long_.flac")) + ".flac"
TAGS = {"title": "Test Title", "artist": "Test Artist", "album": "Test Album", "track": "3/9"}
COVER_NAME = "tag_cover_ref.jpg"
# Frequency in Hz, gain in dB, Q: ten peaking filters in AutoEq's own layout.
EQ_FILTERS = (
    (31, 3.0, 1.41), (62, 2.5, 1.41), (125, 1.0, 1.41), (250, -1.5, 1.41), (500, -2.0, 1.41),
    (1000, 0.5, 1.41), (2000, 2.0, 1.41), (4000, -3.0, 2.00), (8000, 4.0, 2.00),
    (12000, -2.5, 0.70),
)
EQ_PREAMP_DB = -6.0

# LAME's 128 kbit/s preset multiplies its input by 0.95 on top of --scale.
LAME_UNITY_SCALE = f"{1 / 0.95:.7f}"
BITEXACT = ("-map_metadata", "-1", "-fflags", "+bitexact", "-flags:v", "+bitexact",
            "-flags:a", "+bitexact", "-threads", "1")


class Fixture(NamedTuple):
    name: str  # path inside the pack, with "/"
    kind: str  # audio, corrupt, lyrics, playlist, cue, eq or image
    format: str
    lossless: bool = False
    tags: "dict[str, str] | None" = None


class Built(NamedTuple):
    fixtures: "tuple[Fixture, ...]"
    missing: "tuple[str, ...]" = ()


class Folders(NamedTuple):
    out: Path  # the pack
    work: Path  # scratch files that do not belong in it


def _audio(name: str, file_format: str, lossless: bool = True, tagged: bool = False) -> Fixture:
    return Fixture(name, "audio", file_format, lossless, TAGS if tagged else None)


def _source(folders: Folders, rate: int, bits: int, seconds: int = SHORT_S,
            freqs: "tuple[int, int]" = TWO_TONE) -> Path:
    """A WAV for the encoders to read, made once."""
    path = folders.work / f"{rate}_{bits}_{seconds}_{freqs[0]}_{freqs[1]}.wav"
    if not path.exists():
        pcm = fixture_signals.tone(freqs, rate, bits, rate * seconds)
        fixture_signals.write_wav(path, pcm, rate, bits)
    return path


def _ffmpeg(source: Path, target: Path, *codec: str) -> None:
    run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-i", str(source), *codec,
         *BITEXACT, str(target)])


def _flac(source: Path, target: Path, *options: str) -> None:
    run(["flac", "--silent", "--force", "--no-preserve-modtime", *options,
         "-o", str(target), str(source)])


def _lame(source: Path, target: Path, *options: str) -> None:
    run(["lame", "--quiet", "--cbr", "-b", "128", "--scale", LAME_UNITY_SCALE, *options,
         str(source), str(target)])


def build_main(folders: Folders) -> Built:
    out = folders.out
    _flac(_source(folders, 44100, 16, MAIN_S), out / "test.flac")
    shutil.copyfile(out / "test.flac", out / "Podcasts" / "test.flac")
    lines = []
    for index in range(LRC_LINES):
        minutes, seconds = divmod(index * LRC_STEP_S, 60)
        lines.append(f"[{minutes:02d}:{seconds:02d}.00]Line {index}\n")
    (out / "test.lrc").write_bytes("".join(lines).encode())
    return Built((_audio("test.flac", "flac"), _audio("Podcasts/test.flac", "flac"),
                  Fixture("test.lrc", "lyrics", "lrc")))


def build_formats(folders: Folders) -> Built:
    """One short two-tone file per container and codec."""
    test = folders.out / "test"
    cd = _source(folders, 44100, 16)
    hires = _source(folders, 96000, 24)
    top = _source(folders, 192000, 24)
    shutil.copyfile(cd, test / "wav_44100_16.wav")
    shutil.copyfile(hires, test / "wav_96000_24.wav")
    shutil.copyfile(top, test / "wav_192000_24.wav")
    _ffmpeg(cd, test / "aiff_44100_16.aiff", "-c:a", "pcm_s16be")
    _flac(cd, test / "flac_44100_16.flac")
    _flac(hires, test / "flac_96000_24.flac")
    _flac(top, test / "flac_192000_24.flac")
    _lame(cd, test / "mp3_44100.mp3")
    _ffmpeg(cd, test / "aac_44100.m4a", "-c:a", "aac", "-b:a", "128k", "-f", "ipod")
    _ffmpeg(hires, test / "alac_96000_24.m4a", "-c:a", "alac", "-sample_fmt", "s32p",
            "-f", "ipod")
    _ffmpeg(cd, test / "vorbis_44100.ogg", "-c:a", "libvorbis", "-q:a", "5")
    _ffmpeg(_source(folders, 48000, 16), test / "opus_48000.opus",
            "-c:a", "libopus", "-b:a", "128k")
    _ffmpeg(cd, test / "wma_44100.wma", "-c:a", "wmav2", "-b:a", "128k")
    _ffmpeg(cd, test / "mka_flac.mka", "-c:a", "flac", "-f", "matroska")
    lossless = (("wav_44100_16.wav", "wav"), ("wav_96000_24.wav", "wav"),
                ("wav_192000_24.wav", "wav"), ("aiff_44100_16.aiff", "aiff"),
                ("flac_44100_16.flac", "flac"), ("flac_96000_24.flac", "flac"),
                ("flac_192000_24.flac", "flac"), ("alac_96000_24.m4a", "m4a"),
                ("mka_flac.mka", "mka"))
    lossy = (("mp3_44100.mp3", "mp3"), ("aac_44100.m4a", "m4a"), ("vorbis_44100.ogg", "ogg"),
             ("opus_48000.opus", "opus"), ("wma_44100.wma", "wma"))
    return Built(tuple(_audio(f"test/{name}", fmt) for name, fmt in lossless)
                 + tuple(_audio(f"test/{name}", fmt, lossless=False) for name, fmt in lossy))


def _build_optional(folders: Folders, name: str, command: "list[str]") -> Built:
    """A file whose encoder may be absent: listed as missing, never fatal."""
    target = folders.out / name
    tool = command[0]
    if shutil.which(tool):
        try:
            run(command)
            return Built((_audio(name, target.suffix[1:]),))
        except ToolError as error:
            print(f"warning: {error}", file=sys.stderr)
    target.unlink(missing_ok=True)
    return Built((), (name,))


def build_extras(folders: Folders) -> Built:
    """DSD, the long hi-res file, the AutoEq sample and the optional formats."""
    test = folders.out / "test"
    fixture_dsd.write_dsf(test / "dsd64.dsf", DSD64_HZ, SHORT_S, DSD_TONE_HZ)
    fixture_dsd.write_dff(test / "dsd64.dff", DSD64_HZ, SHORT_S, DSD_TONE_HZ)
    fixture_dsd.write_dsf(test / "dsd128.dsf", DSD128_HZ, SHORT_S, DSD_TONE_HZ)
    _flac(_source(folders, 192000, 24, LONG_S), test / "flac_192000_24_long.flac")
    eq = [f"Preamp: {EQ_PREAMP_DB} dB\n"] + [
        f"Filter {number}: ON PK Fc {hz} Hz Gain {gain} dB Q {q:.2f}\n"
        for number, (hz, gain, q) in enumerate(EQ_FILTERS, start=1)]
    (test / "autoeq_sample.txt").write_bytes("".join(eq).encode())
    cd = _source(folders, 44100, 16)
    wavpack = _build_optional(folders, "test/wv_44100_16.wv", [
        "wavpack", "-q", "-y", str(cd), "-o", str(test / "wv_44100_16.wv")])
    ape = _build_optional(folders, "test/ape_44100_16.ape", [
        "mac", str(cd), str(test / "ape_44100_16.ape"), "-c2000"])
    fixtures = (_audio("test/dsd64.dsf", "dsf"), _audio("test/dsd64.dff", "dff"),
                _audio("test/dsd128.dsf", "dsf"),
                _audio("test/flac_192000_24_long.flac", "flac"),
                Fixture("test/autoeq_sample.txt", "eq", "txt"))
    return Built(fixtures + wavpack.fixtures + ape.fixtures, wavpack.missing + ape.missing)


def build_gapless(folders: Folders) -> Built:
    test = folders.out / "test"
    halves = (("gapless_a.flac", 0), ("gapless_b.flac", GAPLESS_SPLIT))
    for name, start in halves:
        source = folders.work / f"{name}.wav"
        pcm = fixture_signals.tone(ONE_TONE, 44100, 16, GAPLESS_SPLIT, start=start)
        fixture_signals.write_wav(source, pcm, 44100, 16)
        _flac(source, test / name)
    _flac(_source(folders, 48000, 16, freqs=ONE_TONE), test / "gapless_c_48k.flac")
    return Built(tuple(_audio(f"test/{name}", "flac") for name in
                       ("gapless_a.flac", "gapless_b.flac", "gapless_c_48k.flac")))


def build_tags(folders: Folders) -> Built:
    """The same tags and cover in ID3v2, Vorbis comments and MP4 atoms."""
    test = folders.out / "test"
    # Outside test/, which holds exactly the files a player would be shown.
    cover = folders.out / COVER_NAME
    picture = folders.work / "cover.ppm"
    fixture_signals.write_cover_ppm(picture)
    _ffmpeg(picture, cover, "-frames:v", "1", "-c:v", "mjpeg", "-q:v", "3",
            "-pix_fmt", "yuvj420p", "-f", "image2", "-update", "1")
    cd = _source(folders, 44100, 16)
    _lame(cd, test / "tag_id3.mp3", "--id3v2-only", "--tt", TAGS["title"],
          "--ta", TAGS["artist"], "--tl", TAGS["album"], "--tn", TAGS["track"],
          "--ti", str(cover))
    number, total = TAGS["track"].split("/")
    comments = {"TITLE": TAGS["title"], "ARTIST": TAGS["artist"], "ALBUM": TAGS["album"],
                "TRACKNUMBER": number, "TRACKTOTAL": total}
    options = [part for key, value in comments.items() for part in ("-T", f"{key}={value}")]
    _flac(_source(folders, 44100, 16, MAIN_S), test / "tag_vorbis.flac", *options,
          f"--picture=3|image/jpeg|||{cover}")
    metadata = [part for key, value in TAGS.items()
                for part in ("-metadata", f"{key}={value}")]
    run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-i", str(cd), "-i", str(cover),
         "-map", "0:a", "-map", "1:v", "-c:a", "aac", "-b:a", "128k", "-c:v", "copy",
         "-disposition:v:0", "attached_pic", *BITEXACT, *metadata, "-f", "ipod",
         str(test / "tag_mp4.m4a")])
    return Built((_audio("test/tag_id3.mp3", "mp3", lossless=False, tagged=True),
                  _audio("test/tag_vorbis.flac", "flac", tagged=True),
                  _audio("test/tag_mp4.m4a", "m4a", lossless=False, tagged=True),
                  Fixture(COVER_NAME, "image", "jpg")))


def build_playlists(folders: Folders) -> Built:
    test = folders.out / "test"
    m3u = ("flac_44100_16.flac", "mp3_44100.mp3", UNICODE_NAME)
    entries = "".join(f"#EXTINF:{SHORT_S},{name}\n{name}\n" for name in m3u)
    (test / "list.m3u8").write_bytes(f"#EXTM3U\n{entries}".encode())
    pls = ("wav_44100_16.wav", "flac_44100_16.flac", "mp3_44100.mp3")
    entries = "".join(
        f"File{number}={name}\nTitle{number}={name}\nLength{number}={SHORT_S}\n"
        for number, name in enumerate(pls, start=1))
    (test / "list.pls").write_bytes(
        f"[playlist]\n{entries}NumberOfEntries={len(pls)}\nVersion=2\n".encode())

    pcm = b"".join(fixture_signals.tone(freqs, 44100, 16, 44100 * SHORT_S)
                   for freqs in ALBUM_TONES)
    source = folders.work / "album.wav"
    fixture_signals.write_wav(source, pcm, 44100, 16)
    _flac(source, test / "album.flac")
    tracks = "".join(
        f'  TRACK {number:02d} AUDIO\n    TITLE "Track {number}"\n'
        f"    INDEX 01 00:{(number - 1) * SHORT_S:02d}:00\n"
        for number in range(1, len(ALBUM_TONES) + 1))
    (test / "album.cue").write_bytes(
        f'PERFORMER "{TAGS["artist"]}"\nTITLE "{TAGS["album"]}"\n'
        f'FILE "album.flac" WAVE\n{tracks}'.encode())
    return Built((Fixture("test/list.m3u8", "playlist", "m3u8"),
                  Fixture("test/list.pls", "playlist", "pls"),
                  Fixture("test/album.cue", "cue", "cue"),
                  _audio("test/album.flac", "flac")))


def build_edges(folders: Folders) -> Built:
    """Damaged and awkwardly named files. Needs build_formats first."""
    test = folders.out / "test"
    good = test / "flac_44100_16.flac"
    data = good.read_bytes()
    (test / "corrupt_truncated.flac").write_bytes(data[:len(data) * TRUNCATE_PERCENT // 100])
    (test / "empty.mp3").write_bytes(b"")
    shutil.copyfile(good, test / UNICODE_NAME)
    shutil.copyfile(good, test / LONG_NAME)
    return Built((Fixture("test/corrupt_truncated.flac", "corrupt", "flac"),
                  Fixture("test/empty.mp3", "corrupt", "mp3"),
                  _audio(f"test/{UNICODE_NAME}", "flac"),
                  _audio(f"test/{LONG_NAME}", "flac")))


BUILDERS = (build_main, build_formats, build_extras, build_gapless, build_tags,
            build_playlists, build_edges)
