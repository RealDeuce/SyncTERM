"""Compare 8-bit Sound Blaster PCM converted for the SyncTERM stereo mixer."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave


def check(exe, directory, name, raw, rate, output):
    subprocess.run([exe, directory, name, output], check=True)
    pcm = output.read_bytes()
    count = len(raw) * 44100 // rate
    assert len(pcm) == count * 4
    for n, (left, right) in enumerate(struct.iter_unpack("<hh", pcm)):
        first, fraction = divmod(n * rate, 44100)
        a = (raw[first] - 128) * 256
        b = (raw[min(first + 1, len(raw) - 1)] - 128) * 256
        delta = (b - a) * fraction
        expected = a + abs(delta) // 44100 * (-1 if delta < 0 else 1)
        assert left == right == expected, (name, n, expected, left, right)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        output = directory / "audio.pcm"
        sample = directory / "METAL.SND"
        raw = bytes([0, 255, 128, 16, 32, 128])
        sample.write_bytes(bytes([77, 0]) + raw)
        check(sys.argv[1], directory, sample.name, raw, 5586, output)
        for bad in (b"", b"\x4d", b"\x4d\0", b"\x4d\1\x80"):
            sample.write_bytes(bad)
            assert subprocess.run([sys.argv[1], directory, sample.name, output]).returncode == 2
        if len(sys.argv) == 3:
            reference = Path(sys.argv[2])
            originals = list((reference / "assets/sounds").glob("*.wav"))
            assert len(originals) == 10, "Expected the ten original sound extractions"
            for path in originals:
                with wave.open(str(path)) as src:
                    check(sys.argv[1], reference / "mkdoor/metal/METAL", path.stem.upper() + ".SND",
                          src.readframes(src.getnframes()), src.getframerate(), output)
