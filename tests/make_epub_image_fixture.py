#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate an image archive using original, solid-color 12x8 test images."""
from base64 import b64decode
from pathlib import Path
import sys
from zipfile import ZipFile

RED = (
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIsIxwcKDcpLDAxNDQ0Hyc5PTgyPC4zNDL"
    "/2wBDAQkJCQwLDBgNDRgyIRwhMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjL/wAARCAAIAAwDASIAAhEBAxEB"
    "/8QAFQABAQAAAAAAAAAAAAAAAAAAAAb/xAAUEAEAAAAAAAAAAAAAAAAAAAAA/8QAFQEBAQAAAAAAAAAAAAAAAAAABQf/xAAUEQEAAAAAAAAAAAAAAAAAAAAA"
    "/9oADAMBAAIRAxEAPwCZAArK/9k="
)
GREEN = "iVBORw0KGgoAAAANSUhEUgAAAAwAAAAICAYAAADN5B7xAAAAGElEQVR42mNk+MXQwEACYGIgEYxqIAYAAEzCAYpi2+S1AAAAAElFTkSuQmCC"

path = Path(sys.argv[1])
red = b64decode(RED)
# An APP2 block pushes the dimensions past the old 32 KiB probe bound.
metadata = b"\xff\xe2" + (33 * 1024 + 2).to_bytes(2, "big") + bytes(33 * 1024)
Path(str(path) + ".records").write_bytes(b"start" + red[:2] + metadata + red[2:] + b"different record")
with ZipFile(path, "w") as archive:
    jpeg = bytearray(red)
    frame = jpeg.index(b"\xff\xc0")
    jpeg[frame + 5:frame + 9] = b"\x08\x00\x08\x00"
    archive.writestr("OPS/images/a b.jpg", red)
    archive.writestr("OPS/images/alpha.png", b64decode(GREEN))
    archive.writestr("OPS/images/broken.jpg", b"\xff\xd8broken")
    archive.writestr("OPS/images/oversized.jpg", jpeg)
