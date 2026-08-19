"""Product version shared by the host companion and firmware build metadata."""

from pathlib import Path


PRODUCT_VERSION = (Path(__file__).resolve().parents[2] / "VERSION").read_text(
    encoding="utf-8"
).strip()
