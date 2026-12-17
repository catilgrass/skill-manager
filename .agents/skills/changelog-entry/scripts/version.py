"""Version interface for the changelog skill.

The project version lives in `version.txt` at the repository root.
"""

from __future__ import annotations

from pathlib import Path

# Files `set_version` rewrites, relative to the repository root.
VERSION_FILES: tuple[str, ...] = ("version.txt",)


def get_version(root: Path) -> str | None:
    """Return the project version as a string, or None when there is none."""
    path = root / "version.txt"
    try:
        value = path.read_text(encoding="utf-8").strip()
    except FileNotFoundError:
        return None
    return value or None


def set_version(root: Path, version: str) -> None:
    """Write `version` into the project's version source."""
    (root / "version.txt").write_bytes((version + "\n").encode("utf-8"))
