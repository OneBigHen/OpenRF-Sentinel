"""Build deterministic OpenRF firmware, Explorer, and checksum artifacts."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import tempfile
import zipfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
LITTLEFS_BLOCK_SIZE = 4096
LITTLEFS_PAGE_SIZE = 256
RELEASE_EPOCH = 946684800  # 2000-01-01T00:00:00Z


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _run(command: list[str]) -> None:
    subprocess.run(command, cwd=ROOT, check=True)


def _version() -> str:
    value = (ROOT / "VERSION").read_text(encoding="utf-8").strip()
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", value):
        raise SystemExit("VERSION is not semantic major.minor.patch")
    return value


def _assert_clean() -> None:
    for command in (("git", "diff", "--quiet"), ("git", "diff", "--cached", "--quiet")):
        subprocess.run(command, cwd=ROOT, check=True)


def _deterministic_zip(destination: Path) -> None:
    package_root = ROOT / "host" / "sdr_companion"
    with zipfile.ZipFile(destination, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        paths = [
            path for path in sorted(package_root.rglob("*"))
            if path.is_file() and "__pycache__" not in path.parts and path.suffix != ".pyc"
        ]
        for path in [ROOT / "VERSION", *paths]:
            relative = path.relative_to(ROOT).as_posix()
            info = zipfile.ZipInfo(relative, date_time=(1980, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            archive.writestr(info, path.read_bytes())


def _mklittlefs_path() -> Path:
    candidates = [
        shutil.which("mklittlefs"),
        Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
        / "packages" / "tool-mklittlefs" / "mklittlefs",
    ]
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return Path(candidate)
    raise SystemExit("mklittlefs is required for deterministic filesystem artifacts")


def _deterministic_filesystem(destination: Path, size: int) -> None:
    if os.name != "posix":
        raise SystemExit("deterministic LittleFS artifacts require a POSIX build host")
    compiler = shutil.which("cc") or shutil.which("gcc")
    if not compiler:
        raise SystemExit("cc or gcc is required for deterministic filesystem artifacts")

    with tempfile.TemporaryDirectory(prefix="openrf-release-fs-") as temporary:
        staged_data = Path(temporary) / "data"
        shutil.copytree(ROOT / "data", staged_data)
        for path in [staged_data, *staged_data.rglob("*")]:
            os.utime(path, (RELEASE_EPOCH, RELEASE_EPOCH), follow_symlinks=False)

        shim = Path(temporary) / "fixed-time.so"
        subprocess.run(
            [compiler, "-shared", "-fPIC", "-x", "c", "-", "-o", str(shim)],
            input=(
                "#include <time.h>\n"
                "time_t time(time_t *out) {\n"
                f"    const time_t fixed = {RELEASE_EPOCH};\n"
                "    if (out) *out = fixed;\n"
                "    return fixed;\n"
                "}\n"
            ),
            text=True,
            check=True,
        )
        environment = os.environ.copy()
        preload = environment.get("LD_PRELOAD")
        environment["LD_PRELOAD"] = f"{shim}:{preload}" if preload else str(shim)
        subprocess.run(
            [
                str(_mklittlefs_path()),
                "-c",
                str(staged_data),
                "-s",
                str(size),
                "-p",
                str(LITTLEFS_PAGE_SIZE),
                "-b",
                str(LITTLEFS_BLOCK_SIZE),
                str(destination),
            ],
            cwd=ROOT,
            env=environment,
            check=True,
        )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--skip-build", action="store_true", help="reuse existing PlatformIO binaries")
    args = parser.parse_args()

    _assert_clean()
    version = _version()
    source_sha = subprocess.run(
        ["git", "rev-parse", "HEAD"], cwd=ROOT, check=True, capture_output=True, text=True
    ).stdout.strip()
    if not source_sha:
        raise SystemExit("could not resolve source SHA")
    if not args.skip_build:
        _run(["pio", "run", "-e", "esp32dev"])
        _run(["pio", "run", "-e", "esp32dev", "--target", "buildfs"])

    build_dir = ROOT / ".pio" / "build" / "esp32dev"
    firmware_source = build_dir / "firmware.bin"
    filesystem_source = build_dir / "littlefs.bin"
    if not firmware_source.is_file() or not filesystem_source.is_file():
        raise SystemExit("PlatformIO firmware.bin and littlefs.bin are both required")
    _deterministic_filesystem(filesystem_source, filesystem_source.stat().st_size)

    output = args.output_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    firmware = output / f"openrf-platform-v{version}-esp32dev-firmware.bin"
    filesystem = output / f"openrf-platform-v{version}-littlefs.bin"
    explorer = output / f"openrf-sdr-companion-v{version}.zip"
    shutil.copyfile(firmware_source, firmware)
    shutil.copyfile(filesystem_source, filesystem)
    _deterministic_zip(explorer)

    artifacts = []
    for role, path in (("firmware", firmware), ("filesystem", filesystem), ("explorer", explorer)):
        artifacts.append({
            "role": role,
            "file": path.name,
            "bytes": path.stat().st_size,
            "sha256": _sha256(path),
        })
    manifest = {
        "product": "OpenRF Platform",
        "version": version,
        "source_sha": source_sha,
        "firmware_environment": "esp32dev",
        "explorer_version": version,
        "database_schema_version": 1,
        "artifacts": artifacts,
    }
    manifest_path = output / "openrf-release-manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    checksum_paths = [firmware, filesystem, explorer, manifest_path]
    checksums = "".join(f"{_sha256(path)}  {path.name}\n" for path in checksum_paths)
    (output / "SHA256SUMS").write_text(checksums, encoding="utf-8")
    print(json.dumps({"source_sha": source_sha, "version": version, "output_dir": str(output), "artifacts": artifacts}, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
