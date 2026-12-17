#!/usr/bin/env python3
"""Render GitHub release notes from the archived CHANGELOG.md section."""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

HEADING = re.compile(r"^(#+)\s+(\S+)\s+\(([^)]+)\)\s*$")


def git(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        ["git", *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        check=False,
    )


def extract_section(text: str, version: str) -> str:
    lines = text.splitlines()
    start = -1
    level = 1
    status = ""
    for index, line in enumerate(lines):
        match = HEADING.match(line)
        if match and match.group(2) == version:
            start = index
            level = len(match.group(1))
            status = match.group(3).strip()
            break
    if start < 0:
        raise SystemExit(f"CHANGELOG.md has no section for {version}")
    if status == "Unreleased":
        raise SystemExit(
            f"{version} is still marked Unreleased in CHANGELOG.md; archive it first"
        )
    end = len(lines)
    for index in range(start + 1, len(lines)):
        match = re.match(r"^(#+)\s+", lines[index])
        if match and len(match.group(1)) <= level:
            end = index
            break
    section = "\n".join(lines[start:end]).strip()
    if not section:
        raise SystemExit(f"CHANGELOG.md section for {version} is empty")
    return section


def absolute_links(section: str, repo: str, tag: str, details: str) -> str:
    base = f"https://github.com/{repo}/blob/{tag}/"
    pattern = re.compile(r"\]\((" + re.escape(details) + r")(#[^)]*)?\)")
    return pattern.sub(lambda m: f"]({base}{m.group(1)}{m.group(2) or ''})", section)


def contributors(tag: str) -> list[str]:
    previous = git("describe", "--tags", "--abbrev=0", f"{tag}^")
    revision = f"{previous.stdout.strip()}..{tag}" if previous.returncode == 0 else tag
    log = git("log", revision, "--format=%aN")
    names: list[str] = []
    seen: set[str] = set()
    for line in log.stdout.splitlines():
        name = line.strip()
        if name and name not in seen:
            seen.add(name)
            names.append(name)
    return sorted(names, key=str.casefold)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--version", required=True)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--changelog", default="CHANGELOG.md")
    parser.add_argument("--details", default="CHANGELOG-DETAILS.md")
    parser.add_argument("--output", required=True)
    args = parser.parse_args()

    repo = os.environ.get("GITHUB_REPOSITORY", "")
    if not repo:
        print("GITHUB_REPOSITORY is not set", file=sys.stderr)
        return 1

    text = Path(args.changelog).read_text(encoding="utf-8")
    section = extract_section(text, args.version)
    section = absolute_links(section, repo, args.tag, args.details)
    names = contributors(args.tag)

    body = section.rstrip() + "\n"
    if names:
        body += "\nCo: " + ", ".join(names) + "\n"
    Path(args.output).write_text(body, encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
