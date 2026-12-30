#!/usr/bin/env python3
"""Generate synthetic MP3s for the P4 dry tests; no copyrighted recordings."""
import argparse
from pathlib import Path
import subprocess


def main():
    p = argparse.ArgumentParser()
    p.add_argument("directory", type=Path)
    args = p.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    for name, rate, hz, duration, channels, bitrate, no_id3 in (
        ("mono", 44100, 440, 1, 1, 128, True),
        ("stereo", 48000, 880, 14, 2, 192, True),
        ("lsf", 22050, 440, 1, 1, 48, False),
        ("lsf8", 8000, 440, 1, 1, 24, False),
    ):
        opts = ["-id3v2_version", "0"] if no_id3 else []
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                        f"sine=frequency={hz}:sample_rate={rate}:duration={duration}",
                        "-ac", str(channels), "-c:a", "libmp3lame",
                        "-b:a", f"{bitrate}k", "-write_xing", "0", *opts,
                        str(args.directory / (name + ".mp3"))], check=True)
    # Ogg Opus chaining with different channel counts must fail cleanly.
    links = []
    for channels in (1, 2):
        destination = args.directory / f"link{channels}.opus"
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                        "sine=frequency=440:sample_rate=48000:duration=1",
                        "-ac", str(channels), "-c:a", "libopus",
                        str(destination)], check=True)
        links.append(destination.read_bytes())
    (args.directory / "mixed-links.opus").write_bytes(b"".join(links))


if __name__ == "__main__":
    main()
