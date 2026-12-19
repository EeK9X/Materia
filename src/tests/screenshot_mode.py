"""screenshot_mode.py <Materia.exe> [--expect] -- fails if the exe holds the README screenshot mode (--screenshot-demo,
built only with SCREENSHOTS=1), or with --expect, if it doesn't. A release must never hold it."""
import sys

exe = sys.argv[1]
expect = "--expect" in sys.argv[2:]
with open(exe, "rb") as f:
    has = "--screenshot-demo".encode("utf-16-le") in f.read()
if has != expect:
    print(f"{exe}: " + ("holds the screenshot mode: build it without SCREENSHOTS=1" if has else "has no screenshot mode"))
    sys.exit(1)
print(f"{exe}: " + ("screenshot build (never publish it)" if has else "no screenshot mode"))
