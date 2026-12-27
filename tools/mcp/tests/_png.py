"""Minimal pure-stdlib RGB PNG writer and drawing canvas for MCP tests."""

from __future__ import annotations

import struct
import zlib
from pathlib import Path

_PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
_BLACK = 0
_WHITE = 255


def _chunk(chunk_type: bytes, data: bytes) -> bytes:
    body = chunk_type + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


class Canvas:
    """In-memory 8-bit RGB canvas initialized to white."""

    def __init__(self, width: int, height: int) -> None:
        self.width = width
        self.height = height
        self._row_bytes = width * 3
        self._buf = bytearray([_WHITE]) * (self._row_bytes * height)

    def fill_rect(self, x0: int, y0: int, x1: int, y1: int) -> None:
        """Fill an inclusive rectangle [x0, x1] x [y0, y1] with black."""
        left = max(0, x0)
        right = min(self.width - 1, x1)
        top = max(0, y0)
        bottom = min(self.height - 1, y1)
        if left > right or top > bottom:
            return
        span_bytes = bytes([_BLACK]) * ((right - left + 1) * 3)
        start_col = left * 3
        end_col = (right + 1) * 3
        row_bytes = self._row_bytes
        buf = self._buf
        for y in range(top, bottom + 1):
            base = y * row_bytes
            buf[base + start_col : base + end_col] = span_bytes

    def stroke_rect(self, x0: int, y0: int, x1: int, y1: int, width: int = 1) -> None:
        """Draw a black rectangle outline of the given stroke width."""
        w = max(1, width)
        self.fill_rect(x0, y0, x1, y0 + w - 1)
        self.fill_rect(x0, y1 - w + 1, x1, y1)
        self.fill_rect(x0, y0, x0 + w - 1, y1)
        self.fill_rect(x1 - w + 1, y0, x1, y1)

    def hline(self, x0: int, x1: int, y: int, width: int = 1) -> None:
        """Draw a horizontal black line from x0 to x1 centered around y."""
        half = width // 2
        self.fill_rect(x0, y - half, x1, y - half + width - 1)

    def save_png(self, path: Path, dpi: tuple[int, int] = (300, 300)) -> None:
        """Write the canvas as an 8-bit RGB PNG with a pHYs DPI chunk."""
        row_bytes = self._row_bytes
        buf = self._buf
        raw = bytearray((row_bytes + 1) * self.height)
        out_stride = row_bytes + 1
        for y in range(self.height):
            src = y * row_bytes
            dst = y * out_stride
            raw[dst] = 0  # filter type None
            raw[dst + 1 : dst + out_stride] = buf[src : src + row_bytes]

        ppm_x = round(dpi[0] / 0.0254)
        ppm_y = round(dpi[1] / 0.0254)
        ihdr = struct.pack(">IIBBBBB", self.width, self.height, 8, 2, 0, 0, 0)
        phys = struct.pack(">IIB", ppm_x, ppm_y, 1)
        idat = zlib.compress(raw, level=1)

        png = (
            _PNG_SIGNATURE
            + _chunk(b"IHDR", ihdr)
            + _chunk(b"pHYs", phys)
            + _chunk(b"IDAT", idat)
            + _chunk(b"IEND", b"")
        )
        path.write_bytes(png)
