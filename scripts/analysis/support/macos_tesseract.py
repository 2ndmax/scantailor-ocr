"""Keep Homebrew's Tesseract compatible with the macOS analysis runner."""

import os
import re
import subprocess
from pathlib import Path


def version(value):
    if not re.fullmatch(r"[0-9]+\.[0-9]+(?:\.[0-9]+)?", value):
        raise ValueError(f"Invalid macOS version: {value}")
    major, minor, patch = (value.split(".") + ["0"])[:3]
    return int(major), int(minor), int(patch)


def minimum_version():
    prefix = subprocess.check_output(["brew", "--prefix", "tesseract"], text=True).strip()
    library = Path(prefix) / "lib/libtesseract.dylib"
    info = subprocess.check_output(["xcrun", "vtool", "-arch", "arm64", "-show-build", library], text=True)
    match = re.search(r"^[ \t]*minos[ \t]+([0-9.]+)[ \t]*$", info, re.MULTILINE)
    if not match:
        raise ValueError(f"Cannot determine minimum macOS version for {library}: {info}")
    return match.group(1)


def ensure_compatible(target):
    minimum = minimum_version()
    print(f"Tesseract requires macOS {minimum}, targeting {target}", flush=True)
    if version(minimum) <= version(target):
        return

    subprocess.run(
        ["brew", "reinstall", "--build-from-source", "tesseract"],
        env=dict(os.environ, MACOSX_DEPLOYMENT_TARGET=target, HOMEBREW_NO_INSTALLED_DEPENDENTS_CHECK="1"),
        check=True,
    )
    minimum = minimum_version()
    if version(minimum) > version(target):
        raise RuntimeError(f"Rebuilt Tesseract still requires macOS {minimum}, targeting {target}")
    print(f"Rebuilt Tesseract requires macOS {minimum}")


if __name__ == "__main__":
    ensure_compatible(os.environ["MACOSX_DEPLOYMENT_TARGET"])
