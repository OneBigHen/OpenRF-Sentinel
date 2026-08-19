"""Fail on common committed credential shapes without scanning ignored runtime data."""

from __future__ import annotations

import re
import subprocess
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
PATTERNS = (
    re.compile(r"-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----"),
    re.compile(r"\b(?:ghp|github_pat|glpat|xox[baprs])-[-_A-Za-z0-9]{12,}\b"),
    re.compile(r"\bsk-[A-Za-z0-9]{20,}\b"),
    re.compile(r"(?:password|token|api[_-]?key|secret)\s*[:=]\s*['\"][^'\"]{12,}['\"]", re.I),
)
PLACEHOLDER_VALUES = ("secret-value", "changeme", "replace-me", "example-token")


def main() -> int:
    names = subprocess.run(
        ["git", "ls-files", "-z"], cwd=ROOT, check=True, capture_output=True
    ).stdout.split(b"\0")
    findings: list[str] = []
    for raw_name in names:
        if not raw_name:
            continue
        path = ROOT / os_path(raw_name)
        try:
            text = path.read_text(encoding="utf-8")
        except (OSError, UnicodeDecodeError):
            continue
        for line_number, line in enumerate(text.splitlines(), 1):
            if any(value in line.lower() for value in PLACEHOLDER_VALUES):
                continue
            if any(pattern.search(line) for pattern in PATTERNS):
                findings.append(f"{raw_name.decode('utf-8', 'replace')}:{line_number}")
    if findings:
        print("credential-like content found:")
        print("\n".join(findings))
        return 1
    print(f"secret scan passed: {len(names) - 1} tracked paths")
    return 0


def os_path(value: bytes) -> str:
    return value.decode("utf-8", "surrogateescape")


if __name__ == "__main__":
    raise SystemExit(main())
