#!/usr/bin/env python3
"""Changelog editor for the changelog-entry agent skill.

It owns the configured details file, generates the summary from it, and moves the
project version through `config.py` and `version.py` beside this script. This
file and the other fixed modules are overwritten on update; project-specific
edits belong in `config.py` and `version.py`.
"""

from __future__ import annotations

import os
import shlex
import subprocess
import sys
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import config as skill_config  # noqa: E402
import version as version_hook  # noqa: E402
from conflict import Resolved, resolve_conflicts  # noqa: E402
from document import Category, Document, Entry, slug  # noqa: E402
from draft import read_draft  # noqa: E402
from errors import ChangelogError, NotRepositoryError  # noqa: E402
from util import read_file, rust_lines, write_file  # noqa: E402

DETAILS = skill_config.DETAILS
CHANGELOG = skill_config.CHANGELOG
DRAFT = skill_config.DRAFT
BACKUP = skill_config.BACKUP
REWRITE = skill_config.REWRITE
DETAILS_BACKUP = skill_config.DETAILS_BACKUP
DETAILS_REWRITE = skill_config.DETAILS_REWRITE

EC_NOTHING_NAMED = 1
EC_UNKNOWN_COMMAND = 2
EC_NO_VERSION = 10

DRAFT_TEMPLATE = (
    "---\n"
    "# What changed, in one line.\n"
    'summary: ""\n'
    "# bugfix | optimized | feature | refactor\n"
    "category: bugfix\n"
    '# The scopes this touches, primary first: ["app", "cli", "sync"].\n'
    "scope: []\n"
    "# Whether this is an incompatible change.\n"
    "breaking: false\n"
    "---\n"
    "\n"
)

HELP = f"""Record what changed, and seal a version when it is released.
USAGE: changelog.py <COMMAND> [ARGS...]

COMMANDS:
   set-version <VERSION>  Set the project version through scripts/version.py
   get-version            Print the project version; exit 10 when it is absent
   write-reset            Reset the draft at {DRAFT}
   write                  Merge the draft into {DETAILS} and regenerate {CHANGELOG}
   render-summary         Regenerate {CHANGELOG} from {DETAILS}
   solve-conflict         Repair merge or rebase conflict markers in the changelog and re-typeset it
   archive                Date the newest Unreleased section, seal it and regenerate {CHANGELOG}

GLOBAL FLAGS:
   --allow-dirty          Go on where a file a command rewrites has changes
   -h, --help             Show this help
"""


def run_git(args: list[str]) -> subprocess.CompletedProcess[bytes]:
    raw = os.environ.get("GIT") or "git"
    words = shlex.split(raw)
    program = words[0] if words else "git"
    command = [program, *words[1:], *args]
    try:
        return subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    except OSError as error:
        raise ChangelogError(f"{program} could not be started: {error}") from error


@dataclass(frozen=True)
class Workspace:
    root: Path

    @classmethod
    def discover(cls) -> "Workspace":
        result = run_git(["-C", str(Path.cwd()), "rev-parse", "--show-toplevel"])
        if result.returncode != 0:
            raise NotRepositoryError("not inside a git repository")
        root = result.stdout.decode("utf-8", "replace").strip()
        if not root:
            raise NotRepositoryError("not inside a git repository")
        return cls(Path(root))

    def path(self, relative: str) -> Path:
        return self.root / relative


def porcelain(root: Path) -> str:
    result = run_git(["-C", str(root), "status", "--porcelain"])
    if result.returncode != 0:
        raise ChangelogError(f"git failed with exit code {result.returncode}")
    return result.stdout.decode("utf-8", "replace")


def named_paths(line: str) -> list[str]:
    if len(line) < 3:
        return []
    rest = line[3:].strip()
    return [part.strip().strip('"') for part in rest.split(" -> ")]


def changed_lines(porcelain_text: str, paths: list[str]) -> list[str]:
    return [
        line
        for line in rust_lines(porcelain_text)
        if any(path in paths for path in named_paths(line))
    ]


def ensure_unmodified(workspace: Workspace, allow_dirty: bool, rewritten: list[str]) -> None:
    if allow_dirty:
        return
    changed = changed_lines(porcelain(workspace.root), rewritten)
    if changed:
        detail = "\n".join(changed)
        raise ChangelogError(
            "a file this run rewrites has changes in it:\n"
            f"{detail}\n"
            "commit or stash them, or pass --allow-dirty"
        )


def replace_atomically(
    target: Path,
    backup: Path,
    rewrite: Path,
    original: str,
    rewritten: str,
) -> None:
    if original == rewritten:
        return
    try:
        target.parent.mkdir(parents=True, exist_ok=True)
    except OSError as error:
        raise ChangelogError(f"creating the directory for {target}: {error}") from error
    try:
        backup.write_bytes(original.encode("utf-8"))
    except OSError as error:
        raise ChangelogError(f"writing the backup: {backup}: {error}") from error
    try:
        rewrite.write_bytes(rewritten.encode("utf-8"))
    except OSError as error:
        raise ChangelogError(f"writing the rewrite: {rewrite}: {error}") from error
    try:
        rewrite.replace(target)
    except OSError as error:
        raise ChangelogError(f"replacing the file: {rewrite} -> {target}: {error}") from error


def write_changelog(workspace: Workspace, original: str, details: str) -> None:
    summary_text = Document.parse(details).render_summary(DETAILS)
    changelog = workspace.path(CHANGELOG)
    summary_original = read_file(changelog, missing_ok=True)

    replace_atomically(
        workspace.path(DETAILS),
        workspace.path(DETAILS_BACKUP),
        workspace.path(DETAILS_REWRITE),
        original,
        details,
    )

    try:
        replace_atomically(
            changelog,
            workspace.path(BACKUP),
            workspace.path(REWRITE),
            summary_original,
            summary_text,
        )
    except ChangelogError as error:
        try:
            write_file(workspace.path(DETAILS), original)
        except ChangelogError as restore:
            print(
                f"the summary could not be written ({error}) and the details could not "
                f"be put back: {restore}",
                file=sys.stderr,
            )
        raise


def validate_version(value: str) -> None:
    def refuse(reason: str) -> None:
        raise ChangelogError(f"`{value}` is not a version: {reason}")

    if not value:
        refuse("it is empty")

    if any(character.isspace() or character in "\"'\\" for character in value):
        refuse("it has whitespace, a quote or a backslash")

    core = value
    suffix: str | None = None
    for index, character in enumerate(value):
        if character in "-+":
            core = value[:index]
            suffix = value[index + 1 :]
            break

    parts = core.split(".")
    if len(parts) != 3:
        refuse("it is not MAJOR.MINOR.PATCH")

    for part in parts:
        if not part or not all("0" <= character <= "9" for character in part):
            refuse("a component is not a number")
        if len(part) > 1 and part.startswith("0"):
            refuse("a component has a leading zero")

    if suffix is not None:
        if not suffix:
            refuse("it has a separator but no suffix")
        if not all(
            character.isascii() and (character.isalnum() or character in ".-+")
            for character in suffix
        ):
            refuse("its suffix has a character a version cannot carry")


def current_version(workspace: Workspace) -> str | None:
    try:
        value = version_hook.get_version(workspace.root)
    except ChangelogError:
        raise
    except Exception as error:  # noqa: BLE001
        raise ChangelogError(f"reading the project version: {error}") from error
    if value is None:
        return None
    text = str(value).strip()
    return text or None


def reject_args(command: str, words: list[str]) -> None:
    if words:
        raise ChangelogError(f"{command} does not take {' '.join(words)}; see `changelog.py --help`")


def command_get_version() -> int:
    try:
        workspace = Workspace.discover()
    except NotRepositoryError:
        return EC_NO_VERSION
    value = current_version(workspace)
    if value is None:
        return EC_NO_VERSION
    print(value)
    return 0


def command_set_version(workspace: Workspace, args: list[str], allow_dirty: bool) -> int:
    if len(args) > 1:
        raise ChangelogError(
            f"set-version does not take {' '.join(args[1:])}; see `changelog.py --help`"
        )
    if not args:
        raise ChangelogError("set-version needs a version: `changelog.py set-version <VERSION>`")
    value = args[0]
    validate_version(value)
    version_files = list(getattr(version_hook, "VERSION_FILES", ()))
    ensure_unmodified(workspace, allow_dirty, version_files)
    try:
        version_hook.set_version(workspace.root, value)
    except ChangelogError:
        raise
    except Exception as error:  # noqa: BLE001
        raise ChangelogError(f"setting the project version: {error}") from error
    print(f"version = {value}", file=sys.stderr)
    return 0


def command_write_reset(workspace: Workspace) -> int:
    draft = workspace.path(DRAFT)
    write_file(draft, DRAFT_TEMPLATE)
    print(f"reset {draft}", file=sys.stderr)
    return 0


def command_write(workspace: Workspace, allow_dirty: bool) -> int:
    draft_path = workspace.path(DRAFT)
    if not draft_path.is_file():
        print(f"no draft at {draft_path}; nothing to write", file=sys.stderr)
        return 0

    category, entry = read_draft(draft_path)
    summary = entry.summary
    version = current_version(workspace)
    if version is None:
        raise ChangelogError(
            f"{workspace.path(DETAILS)}: the project states no version; "
            "wire scripts/version.py or set one first"
        )

    ensure_unmodified(workspace, allow_dirty, [DETAILS, CHANGELOG])

    original = read_file(workspace.path(DETAILS), missing_ok=True)
    document = Document.parse(original)
    document.add_entry(version, category, entry)
    write_changelog(workspace, original, document.render())

    try:
        draft_path.unlink()
    except OSError as error:
        raise ChangelogError(
            f"removing the draft the changelog was written from: {draft_path}: {error}"
        ) from error

    print(f"wrote `{summary}` into {version} (Unreleased)", file=sys.stderr)
    return 0


def command_render_summary(workspace: Workspace) -> int:
    details_path = workspace.path(DETAILS)
    if not details_path.is_file():
        raise ChangelogError(
            f"{details_path}: the changelog details are missing; "
            "restore the file before rendering the summary"
        )
    details = read_file(details_path, missing_ok=False)
    summary_text = Document.parse(details).render_summary(DETAILS)
    changelog_path = workspace.path(CHANGELOG)
    original = read_file(changelog_path, missing_ok=True)
    changed = original != summary_text
    replace_atomically(
        changelog_path,
        workspace.path(BACKUP),
        workspace.path(REWRITE),
        original,
        summary_text,
    )
    if changed:
        print(f"rendered {changelog_path} from {DETAILS}", file=sys.stderr)
    else:
        print(f"{changelog_path} is already up to date", file=sys.stderr)
    return 0


def command_archive(workspace: Workspace, allow_dirty: bool) -> int:
    ensure_unmodified(workspace, allow_dirty, [DETAILS, CHANGELOG])
    date = datetime.now(timezone.utc).strftime("%Y-%m-%d")
    original = read_file(workspace.path(DETAILS), missing_ok=True)
    document = Document.parse(original)
    version = document.archive_newest(date)
    write_changelog(workspace, original, document.render())
    print(f"archived {version} ({date})", file=sys.stderr)
    return 0


def command_solve_conflict(workspace: Workspace) -> int:
    details_path = workspace.path(DETAILS)
    if not details_path.is_file():
        raise ChangelogError(
            f"{details_path}: the changelog details are missing; "
            "restore the file before rendering the summary"
        )
    original = read_file(details_path, missing_ok=False)
    try:
        resolved = resolve_conflicts(original)
    except ChangelogError as error:
        raise ChangelogError(f"{details_path}: unresolved merge conflict: {error}") from error

    document = Document.parse(resolved.text)
    document.normalize()
    details = document.render()
    summary_text = Document.parse(details).render_summary(DETAILS)
    summary_original = read_file(workspace.path(CHANGELOG), missing_ok=True)

    write_changelog(workspace, original, details)

    if resolved.conflicts > 0:
        plural = "" if resolved.conflicts == 1 else "s"
        print(
            f"resolved {resolved.conflicts} conflict{plural} in {DETAILS}",
            file=sys.stderr,
        )
    elif original != details:
        print(f"reformatted {DETAILS}", file=sys.stderr)

    if summary_original != summary_text:
        print(f"rendered {CHANGELOG} from {DETAILS}", file=sys.stderr)

    if resolved.conflicts == 0 and original == details and summary_original == summary_text:
        print(f"nothing to solve in {DETAILS}", file=sys.stderr)

    return 0


def main(argv: list[str]) -> int:
    allow_dirty = False
    words: list[str] = []
    for word in argv:
        if word == "--allow-dirty":
            allow_dirty = True
        else:
            words.append(word)

    if not words:
        print(HELP.rstrip("\n"))
        return EC_NOTHING_NAMED

    command = words[0]
    rest = words[1:]

    if command in ("-h", "--help", "help"):
        print(HELP.rstrip("\n"))
        return 0

    known = {
        "set-version",
        "get-version",
        "write-reset",
        "write",
        "render-summary",
        "solve-conflict",
        "archive",
    }
    if command not in known:
        print(f"no such command: {' '.join(words)}")
        return EC_UNKNOWN_COMMAND

    try:
        if command == "get-version":
            reject_args(command, rest)
            return command_get_version()
        if command == "set-version":
            return command_set_version(Workspace.discover(), rest, allow_dirty)
        if command == "write-reset":
            reject_args(command, rest)
            return command_write_reset(Workspace.discover())
        if command == "write":
            reject_args(command, rest)
            return command_write(Workspace.discover(), allow_dirty)
        if command == "render-summary":
            reject_args(command, rest)
            return command_render_summary(Workspace.discover())
        if command == "solve-conflict":
            reject_args(command, rest)
            return command_solve_conflict(Workspace.discover())
        reject_args(command, rest)
        return command_archive(Workspace.discover(), allow_dirty)
    except ChangelogError as error:
        print(str(error), file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
