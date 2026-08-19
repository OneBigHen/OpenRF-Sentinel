"""Embed the exact Git source commit in every PlatformIO firmware build."""

from pathlib import Path
import re
import subprocess

Import("env")

REPRODUCIBLE_BUILD_EPOCH = "946684800"  # 2000-01-01T00:00:00Z

project_dir = Path(env.subst("$PROJECT_DIR"))
version = (project_dir / "VERSION").read_text(encoding="utf-8").strip()
if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
    raise RuntimeError("VERSION must contain a semantic major.minor.patch value")
build_sha = subprocess.run(
    ["git", "rev-parse", "HEAD"],
    cwd=project_dir,
    check=True,
    capture_output=True,
    text=True,
).stdout.strip()
env.Append(CPPDEFINES=[
    ("OPENRF_BUILD_SHA", f'\\"{build_sha}\\"'),
    ("OPENRF_PRODUCT_VERSION", f'\\"{version}\\"'),
])
env.Append(ENV={"SOURCE_DATE_EPOCH": REPRODUCIBLE_BUILD_EPOCH})
