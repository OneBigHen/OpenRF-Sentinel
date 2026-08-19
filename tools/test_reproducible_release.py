"""Verify that the complete release artifact set is byte-reproducible."""

from __future__ import annotations

import subprocess
import sys
import tempfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
RELEASE_SCRIPT = ROOT / "tools" / "release_artifacts.py"


def _run(destination: Path) -> None:
    result = subprocess.run(
        [sys.executable, str(RELEASE_SCRIPT), "--output-dir", str(destination)],
        cwd=ROOT,
        text=True,
        capture_output=True,
    )
    if result.returncode:
        print(result.stdout)
        print(result.stderr)
        raise SystemExit(result.returncode)


def main() -> int:
    with tempfile.TemporaryDirectory(prefix="openrf-release-reproducibility-") as directory:
        root = Path(directory)
        first = root / "first"
        second = root / "second"
        _run(first)
        _run(second)
        first_files = sorted(path.name for path in first.iterdir() if path.is_file())
        second_files = sorted(path.name for path in second.iterdir() if path.is_file())
        if first_files != second_files:
            raise SystemExit("release artifact sets differ")
        for name in first_files:
            if (first / name).read_bytes() != (second / name).read_bytes():
                raise SystemExit(f"release artifact is not reproducible: {name}")
    print("reproducible release artifacts passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
