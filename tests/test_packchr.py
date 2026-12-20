"""Check packchr's binary outputs and command-line diagnostics."""

from pathlib import Path
import subprocess
import tempfile
import unittest


PACKCHR = Path(__file__).resolve().parents[1] / "packchr"
BLANK = bytes(16)
A = bytes(range(16))
B = bytes(range(15)) + b"\xff"


class PackchrTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.workdir = Path(directory.name)
        self.source = self.workdir / "tiles.chr"
        self.chr = self.workdir / "packchr.chr"
        self.nam = self.workdir / "packchr.nam"

    def run_cli(self, *args, success=True, warning=None):
        result = subprocess.run(
            [PACKCHR, *args], cwd=self.workdir, capture_output=True, timeout=5
        )
        if not success:
            # A signal produces a negative return code.
            self.assertGreater(result.returncode, 0, result.stderr)
            self.assertIn(b"packchr:", result.stderr)
        else:
            self.assertEqual(result.returncode, 0, result.stderr)
            if warning:
                self.assertIn(warning, result.stderr)
                self.assertEqual(result.stderr.count(b"warning:"), 1)
            else:
                self.assertEqual(result.stderr, b"")
        return result.stdout

    def pack(self, data, *options, warning=None):
        self.source.write_bytes(data)
        self.run_cli(*options, self.source.name, warning=warning)
        return self.chr.read_bytes(), self.nam.read_bytes()

    def test_manual_example(self):
        data = b"".join(bytes([c]) * 16 for c in b"AAABBCDEBBBBBDDAAAABABA")
        expected = b"".join(bytes([c]) * 16 for c in b"ABCDE")
        indices = bytes([0, 0, 0, 1, 1, 2, 3, 4, 1, 1, 1, 1, 1,
                         3, 3, 0, 0, 0, 0, 1, 0, 1, 0])
        self.assertEqual(self.pack(data), (expected, indices))

    def test_first_occurrence_and_all_sixteen_bytes(self):
        self.assertEqual(self.pack(B + B + A + BLANK + A + B),
                         (B + A + BLANK, bytes([0, 0, 1, 2, 1, 0])))

    def test_null_tile_is_external_and_independent_of_base(self):
        result = self.pack(BLANK + B + BLANK + A + B,
                           "--null-tile=0xff", "--nametable-base=0x80")
        self.assertEqual(result, (B + A, bytes([255, 128, 255, 129, 128])))

    def test_all_blank_tiles(self):
        self.assertEqual(self.pack(BLANK * 3, "--null-tile=0"), (b"", bytes(3)))

    def test_custom_outputs_and_verbose(self):
        self.source.write_bytes(A + B + A + B)
        stdout = self.run_cli("--character-output=out.chr", "--nametable-output=out.nam",
                              "--verbose", self.source.name)
        self.assertEqual((self.workdir / "out.chr").read_bytes(), A + B)
        self.assertEqual((self.workdir / "out.nam").read_bytes(), bytes([0, 1, 0, 1]))
        self.assertFalse(self.chr.exists())
        self.assertFalse(self.nam.exists())
        self.assertIn(b"compressed size: 50%", stdout)

    def test_padding_only_extends_character_data(self):
        self.assertEqual(self.pack(A + A, "--character-size=0x2001"),
                         (A + bytes(8193 - 16), bytes(2)))
        self.assertEqual(self.pack(A + B, "--character-size=16"), (A + B, bytes([0, 1])))

    def test_empty_input(self):
        self.source.write_bytes(b"")
        self.assertIn(b"empty input", self.run_cli("--verbose", self.source.name))
        self.assertEqual(self.chr.read_bytes(), b"")
        self.assertEqual(self.nam.read_bytes(), b"")
        self.assertEqual(self.pack(b"", "--character-size=32"), (bytes(32), b""))

    def test_partial_tile_is_ignored_with_warning(self):
        for data, expected in [(A[:15], (b"", b"")), (A + B[:1], (A, b"\0"))]:
            with self.subTest(size=len(data)):
                self.assertEqual(self.pack(data, "--verbose", warning=b"multiple of 16"),
                                 expected)

    def test_all_byte_indices_and_large_nametable(self):
        tiles = b"".join(bytes([i]) * 16 for i in range(256))
        self.assertEqual(self.pack(tiles * 5), (tiles, bytes(range(256)) * 5))

    def test_index_wraparound_warns_once(self):
        result = self.pack(A + B + BLANK + B, "--nametable-base=255", warning=b"wrap-around")
        self.assertEqual(result, (A + B + BLANK, bytes([255, 0, 1, 0])))

    def test_information_options(self):
        for option, text in [("--help", b"--null-tile"), ("--usage", b"Usage:"),
                             ("--version", b"packchr ")]:
            with self.subTest(option=option):
                self.assertIn(text, self.run_cli(option))
        self.assertFalse(self.chr.exists())
        self.assertFalse(self.nam.exists())

    def test_argument_errors(self):
        self.source.write_bytes(A)
        self.run_cli(success=False)
        self.run_cli("--unknown", self.source.name, success=False)
        self.run_cli(self.source.name, self.source.name, success=False)

    def test_invalid_numbers(self):
        self.source.write_bytes(A)
        for option in ("--null-tile", "--nametable-base", "--character-size"):
            values = ["", "text", "3x", "-1"]
            if option != "--character-size":
                values.extend(["256", "4294967296", "999999999999999999999"])
            for value in values:
                with self.subTest(option=option, value=value):
                    self.run_cli(f"{option}={value}", self.source.name, success=False)
        self.assertFalse(self.chr.exists())
        self.assertFalse(self.nam.exists())

    def test_input_errors(self):
        self.run_cli("missing.chr", success=False)
        self.run_cli(".", success=False)
        self.assertFalse(self.chr.exists())
        self.assertFalse(self.nam.exists())

    def test_output_open_errors(self):
        self.source.write_bytes(A)
        for option in ("--character-output", "--nametable-output"):
            with self.subTest(option=option):
                self.run_cli(f"{option}=missing/out", self.source.name, success=False)

    def test_conflicting_output_names(self):
        self.source.write_bytes(A)
        self.run_cli("--character-output=packchr.nam", self.source.name, success=False)
        self.assertFalse(self.nam.exists())

    @unittest.skipUnless(Path("/dev/full").exists(), "requires /dev/full")
    def test_write_errors(self):
        self.source.write_bytes(A)
        for option in ("--character-output", "--nametable-output"):
            with self.subTest(option=option):
                self.run_cli(f"{option}=/dev/full", "--character-size=8192",
                             self.source.name, success=False)


if __name__ == "__main__":
    unittest.main()
