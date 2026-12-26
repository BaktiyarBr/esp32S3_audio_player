#!/usr/bin/env python3
"""Host tests for the SD fixture pack tools (make/verify/manifest_get)."""
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from array import array
from pathlib import Path

sys.dont_write_bytecode = True
TOOLS = Path(__file__).resolve().parents[2] / "tools"
sys.path.insert(0, str(TOOLS))

import fixture_dsd  # noqa: E402
import fixture_pack  # noqa: E402
import fixture_signals  # noqa: E402

REQUIRED_TOOLS = ("ffmpeg", "ffprobe", "flac", "lame")
HAVE_TOOLS = all(shutil.which(tool) for tool in REQUIRED_TOOLS)
NEEDS_TOOLS = unittest.skipUnless(HAVE_TOOLS, "ffmpeg, ffprobe, flac and lame are needed")

CORE_FILES = (
    "wav_44100_16.wav", "wav_96000_24.wav", "wav_192000_24.wav", "aiff_44100_16.aiff",
    "flac_44100_16.flac", "flac_96000_24.flac", "flac_192000_24.flac", "mp3_44100.mp3",
    "aac_44100.m4a", "alac_96000_24.m4a", "vorbis_44100.ogg", "opus_48000.opus",
    "wma_44100.wma", "mka_flac.mka", "dsd64.dsf", "dsd64.dff", "dsd128.dsf",
    "flac_192000_24_long.flac", "autoeq_sample.txt",
)
OTHER_FILES = (
    "gapless_a.flac", "gapless_b.flac", "gapless_c_48k.flac", "tag_id3.mp3",
    "tag_vorbis.flac", "tag_mp4.m4a", "list.m3u8", "list.pls", "album.cue", "album.flac",
    "corrupt_truncated.flac", "empty.mp3", "名前_ünï_ñ.flac", "long_" + "x" * 245 + ".flac",
)
EXPECTED_TAGS = {"title": "Test Title", "artist": "Test Artist",
                 "album": "Test Album", "track": "3/9"}


def run_tool(script: str, *args: object, env: "dict[str, str] | None" = None):
    return subprocess.run(
        [sys.executable, str(TOOLS / script), *map(str, args)],
        capture_output=True, text=True, env=env, check=False)


def crc_of_tone(rate: int, bits: int, seconds: int, left: int, right: int) -> str:
    """CRC of the expected decode, computed without the tool's own code."""
    peak = 10 ** (-6 / 20) * (2 ** (bits - 1) - 1)
    period = rate // 100
    block = array("i")
    for n in range(period):
        for freq in (left, right):
            block.append(round(peak * math.sin(2 * math.pi * freq * n / rate)) << (32 - bits))
    if sys.byteorder == "big":
        block.byteswap()
    crc = 0
    for _ in range(seconds * 100):
        crc = zlib.crc32(block.tobytes(), crc)
    return f"{crc:08x}"


class SignalTests(unittest.TestCase):
    def test_tone_peaks_at_minus_six_dbfs(self):
        data = fixture_signals.tone((1000, 1500), rate=44100, bits=16, frames=44100)
        samples = array("h", data)

        self.assertEqual(len(data), 44100 * 2 * 2)
        self.assertAlmostEqual(20 * math.log10(max(samples) / 32767), -6.0, delta=0.05)

    def test_tone_segment_continues_the_same_sine(self):
        whole = fixture_signals.tone((1000, 1000), 44100, 16, 2000)
        head = fixture_signals.tone((1000, 1000), 44100, 16, 700)
        tail = fixture_signals.tone((1000, 1000), 44100, 16, 1300, start=700)

        self.assertEqual(head + tail, whole)


class DsdTests(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.dir)

    def test_dsf_header_describes_stereo_lsb_first_dsd64(self):
        path = self.dir / "a.dsf"

        fixture_dsd.write_dsf(path, rate=2822400, seconds=1, freq=1000)

        data = path.read_bytes()
        self.assertEqual(data[:4], b"DSD ")
        self.assertEqual(struct.unpack_from("<Q", data, 12)[0], len(data))
        fmt = struct.unpack_from("<IIIIIIQI", data, 40)
        self.assertEqual(fmt, (1, 0, 2, 2, 2822400, 1, 2822400, 4096))
        self.assertEqual(fixture_dsd.read_info(path), (2822400, 2, 2822400))

    def test_dff_is_a_well_formed_dsdiff(self):
        path = self.dir / "a.dff"

        fixture_dsd.write_dff(path, rate=2822400, seconds=1, freq=1000)

        data = path.read_bytes()
        self.assertEqual((data[:4], data[12:16]), (b"FRM8", b"DSD "))
        self.assertEqual(struct.unpack_from(">Q", data, 4)[0], len(data) - 12)
        self.assertEqual(fixture_dsd.read_info(path), (2822400, 2, 2822400))

    def test_modulated_bits_carry_the_tone_at_half_scale(self):
        rate, freq = 2822400, 1000
        bits = fixture_dsd.modulate(rate, freq)
        levels = [1 if (byte >> (7 - i)) & 1 else -1 for byte in bits for i in range(8)]

        in_phase = sum(v * math.sin(2 * math.pi * freq * n / rate) for n, v in enumerate(levels))

        self.assertAlmostEqual(2 * in_phase / len(levels), 0.5, delta=0.01)


class OptionalEncoderTests(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.dir)
        self.folders = fixture_pack.Folders(self.dir, self.dir)

    def build(self, command: "list[str]"):
        return fixture_pack._build_optional(self.folders, "x.wv", command)

    def test_absent_encoder_lists_the_file_as_missing(self):
        built = self.build(["no-such-encoder-for-fixtures"])

        self.assertEqual((built.fixtures, built.missing), ((), ("x.wv",)))

    def test_failing_encoder_leaves_no_partial_file(self):
        (self.dir / "x.wv").write_bytes(b"partial")

        built = self.build([sys.executable, "-c", "raise SystemExit('broken')"])

        self.assertEqual(built.missing, ("x.wv",))
        self.assertFalse((self.dir / "x.wv").exists())


class CommandLineTests(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.dir)

    def test_missing_required_tool_exits_3_and_writes_nothing(self):
        (self.dir / "nobin").mkdir()
        out = self.dir / "out"

        result = run_tool("make_fixtures.py", "--out", out,
                          env={**os.environ, "PATH": str(self.dir / "nobin")})

        self.assertEqual(result.returncode, 3)
        self.assertIn("error: ffmpeg not found", result.stdout + result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertFalse(out.exists())

    @NEEDS_TOOLS
    def test_non_empty_directory_is_refused_without_force(self):
        (self.dir / "keep.txt").write_text("mine")

        result = run_tool("make_fixtures.py", "--out", self.dir)

        self.assertEqual(result.returncode, 2)
        self.assertIn("not empty", result.stdout + result.stderr)
        self.assertEqual([p.name for p in self.dir.iterdir()], ["keep.txt"])

    def test_library_size_outside_range_is_rejected(self):
        for count in ("0", "20001"):
            result = run_tool("make_fixtures.py", "--library", count, "--out", self.dir / "o")

            self.assertEqual(result.returncode, 2, count)

    @NEEDS_TOOLS
    def test_library_has_20_artists_40_albums_and_distinct_tags(self):
        out = self.dir / "lib"

        result = run_tool("make_fixtures.py", "--library", 130, "--out", out)

        self.assertEqual(result.returncode, 0, result.stderr)
        tracks = sorted((out / "lib").rglob("*.mp3"))
        self.assertEqual(len(tracks), 130)
        tags = [read_id3(track) for track in tracks]
        self.assertEqual(len({t["TPE1"] for t in tags}), 20)
        self.assertEqual(len({t["TALB"] for t in tags}), 40)
        self.assertEqual(len({t["TIT2"] for t in tags}), 130)
        self.assertGreater(len({t["TCON"] for t in tags}), 1)
        self.assertEqual(len({t["TPE1"] for t in tags[:50]}), 20)

    def test_manifest_get_prints_entry_and_top_level_fields(self):
        manifest = self.dir / "manifest.json"
        manifest.write_text(json.dumps({
            "gapless_ab_pcm_crc32_s32": "00ab12cd",
            "files": [{"name": "test/a.mp3", "rms_dbfs": [-9.03, -9.04], "frames": 441000,
                       "lossless": False, "tags": {"title": "T"}}]}))

        def get(name, field):
            return run_tool("manifest_get.py", manifest, name, field)

        self.assertEqual(get("test/a.mp3", "rms_dbfs").stdout, "-9.03 -9.04\n")
        self.assertEqual(get("test/a.mp3", "frames").stdout, "441000\n")
        self.assertEqual(get("test/a.mp3", "lossless").stdout, "false\n")
        self.assertEqual(get("test/a.mp3", "tags").stdout, '{"title": "T"}\n')
        self.assertEqual(get("-", "gapless_ab_pcm_crc32_s32").stdout, "00ab12cd\n")
        for name, field in (("test/none", "frames"), ("test/a.mp3", "nope"), ("-", "nope")):
            result = get(name, field)
            self.assertEqual(result.returncode, 1)
            self.assertIn("error:", result.stderr)
            self.assertNotIn("Traceback", result.stderr)


def read_id3(path: Path) -> "dict[str, str]":
    data = path.read_bytes()
    size = 0
    for byte in data[6:10]:
        size = (size << 7) | byte
    frames, offset = {}, 10
    while offset < 10 + size:
        name, length = struct.unpack_from(">4sI", data, offset)
        frames[name.decode()] = data[offset + 11:offset + 10 + length].decode("latin-1")
        offset += 10 + length
    return frames


@NEEDS_TOOLS
class PackTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = Path(tempfile.mkdtemp())
        cls.addClassCleanup(shutil.rmtree, cls.dir)
        cls.pack = cls.dir / "sd"
        cls.result = run_tool("make_fixtures.py", "--out", cls.pack)
        if cls.result.returncode != 0:
            raise AssertionError(cls.result.stdout + cls.result.stderr)
        cls.manifest = json.loads((cls.pack / "manifest.json").read_text())
        cls.entries = {entry["name"]: entry for entry in cls.manifest["files"]}

    def test_every_named_file_exists(self):
        for name in CORE_FILES + OTHER_FILES:
            self.assertTrue((self.pack / "test" / name).is_file(), name)
        for name in ("test.flac", "Podcasts/test.flac", "test.lrc", "tag_cover_ref.jpg"):
            self.assertTrue((self.pack / name).is_file(), name)
        self.assertEqual(len(os.fsencode("long_" + "x" * 245 + ".flac")), 255)

    def test_optional_files_are_present_or_listed_as_missing(self):
        for tool, name in (("wavpack", "test/wv_44100_16.wv"), ("mac", "test/ape_44100_16.ape")):
            if shutil.which(tool):
                self.assertIn(name, self.entries)
            else:
                self.assertIn(name, self.manifest["missing"])
                self.assertIn(f"MISSING: {name}", self.result.stdout)

    def test_manifest_lists_exactly_the_generated_files(self):
        on_disk = {p.relative_to(self.pack).as_posix()
                   for p in self.pack.rglob("*") if p.is_file()}

        self.assertEqual(set(self.entries), on_disk - {"manifest.json"})

    def test_lossless_crcs_match_the_requested_signal(self):
        cases = {
            "test.flac": (44100, 16, 120),
            "test/wav_44100_16.wav": (44100, 16, 10),
            "test/aiff_44100_16.aiff": (44100, 16, 10),
            "test/flac_96000_24.flac": (96000, 24, 10),
            "test/alac_96000_24.m4a": (96000, 24, 10),
            "test/wav_192000_24.wav": (192000, 24, 10),
            "test/mka_flac.mka": (44100, 16, 10),
            "test/flac_192000_24_long.flac": (192000, 24, 70),
        }
        for name, (rate, bits, seconds) in cases.items():
            entry = self.entries[name]
            self.assertEqual(
                (entry["sample_rate"], entry["bit_depth"], entry["channels"], entry["frames"]),
                (rate, bits, 2, rate * seconds), name)
            self.assertEqual(entry["pcm_crc32_s32"],
                             crc_of_tone(rate, bits, seconds, 1000, 1500), name)

    def test_lossy_files_have_levels_near_minus_nine_dbfs(self):
        for name in ("mp3_44100.mp3", "aac_44100.m4a", "vorbis_44100.ogg",
                     "opus_48000.opus", "wma_44100.wma"):
            entry = self.entries[f"test/{name}"]
            for level in entry["rms_dbfs"]:
                # Tight enough to catch an encoder that rescales the signal.
                self.assertAlmostEqual(level, -9.03, delta=0.15, msg=name)
            self.assertAlmostEqual(entry["duration"], 10.0, delta=0.1, msg=name)

    def test_dsd_entries_report_native_rate(self):
        for name, rate in (("dsd64.dsf", 2822400), ("dsd64.dff", 2822400),
                           ("dsd128.dsf", 5644800)):
            entry = self.entries[f"test/{name}"]
            self.assertEqual((entry["sample_rate"], entry["bit_depth"], entry["duration"]),
                             (rate, 1, 10.0), name)

    def test_gapless_pair_is_one_continuous_sine(self):
        self.assertEqual(self.entries["test/gapless_a.flac"]["frames"], 441000)
        self.assertEqual(self.entries["test/gapless_b.flac"]["frames"], 441000)
        self.assertEqual(self.manifest["gapless_ab_pcm_crc32_s32"],
                         crc_of_tone(44100, 16, 20, 1000, 1000))
        self.assertEqual(self.entries["test/gapless_c_48k.flac"]["sample_rate"], 48000)

    def test_tag_files_list_expected_tags(self):
        for name in ("tag_id3.mp3", "tag_vorbis.flac", "tag_mp4.m4a"):
            self.assertEqual(self.entries[f"test/{name}"]["tags"], EXPECTED_TAGS, name)
        self.assertAlmostEqual(self.entries["test/tag_vorbis.flac"]["duration"], 120.0, delta=0.1)
        cover = (self.pack / "tag_cover_ref.jpg").read_bytes()
        for name in ("tag_id3.mp3", "tag_vorbis.flac", "tag_mp4.m4a"):
            self.assertIn(cover, (self.pack / "test" / name).read_bytes(), name)

    def test_text_fixtures_have_the_specified_content(self):
        lrc = (self.pack / "test.lrc").read_text().splitlines()
        self.assertEqual((len(lrc), lrc[0], lrc[1], lrc[-1]),
                         (60, "[00:00.00]Line 0", "[00:02.00]Line 1", "[01:58.00]Line 59"))
        eq = (self.pack / "test" / "autoeq_sample.txt").read_text().splitlines()
        self.assertEqual(eq[0], "Preamp: -6.0 dB")
        self.assertEqual(sum(" ON PK Fc " in line for line in eq), 10)
        cue = (self.pack / "test" / "album.cue").read_text()
        self.assertEqual(cue.count("TRACK "), 3)

    def test_copy_in_podcasts_is_byte_identical(self):
        self.assertEqual((self.pack / "test.flac").read_bytes(),
                         (self.pack / "Podcasts" / "test.flac").read_bytes())

    def test_truncated_flac_is_40_percent_of_the_original(self):
        whole = (self.pack / "test" / "flac_44100_16.flac").read_bytes()
        cut = (self.pack / "test" / "corrupt_truncated.flac").read_bytes()

        self.assertEqual(cut, whole[:len(whole) * 40 // 100])
        self.assertEqual((self.pack / "test" / "empty.mp3").stat().st_size, 0)

    def test_second_run_is_byte_identical_and_verifies(self):
        second = self.dir / "sd2"

        self.assertEqual(run_tool("make_fixtures.py", "--out", second).returncode, 0)

        first_files = sorted(p.relative_to(self.pack) for p in self.pack.rglob("*"))
        self.assertEqual(first_files, sorted(p.relative_to(second) for p in second.rglob("*")))
        for name in first_files:
            if (self.pack / name).is_file():
                self.assertEqual((self.pack / name).read_bytes(), (second / name).read_bytes(),
                                 str(name))
        verified = run_tool("verify_fixtures.py", second)
        self.assertEqual(verified.returncode, 0, verified.stdout + verified.stderr)

    def test_verify_reports_each_kind_of_damage(self):
        broken = self.dir / "broken"
        shutil.copytree(self.pack, broken)
        (broken / "test.lrc").write_text("changed\n")
        (broken / "test" / "empty.mp3").unlink()
        shutil.copyfile(broken / "test" / "flac_96000_24.flac",
                        broken / "test" / "flac_44100_16.flac")

        result = run_tool("verify_fixtures.py", broken)

        self.assertEqual(result.returncode, 1)
        for name in ("test.lrc", "test/empty.mp3", "test/flac_44100_16.flac"):
            self.assertIn(f"FAIL {name}", result.stdout)
        self.assertIn("sample_rate", result.stdout)
        self.assertNotIn("Traceback", result.stderr)

    def test_verify_without_a_manifest_fails_cleanly(self):
        result = run_tool("verify_fixtures.py", self.dir / "nothing")

        self.assertEqual(result.returncode, 1)
        self.assertIn("error:", result.stderr)
        self.assertNotIn("Traceback", result.stderr)


if __name__ == "__main__":
    unittest.main()
