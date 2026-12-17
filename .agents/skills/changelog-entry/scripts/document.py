"""Document model for the changelog details and the generated summary."""

from __future__ import annotations

from dataclasses import dataclass, field
from functools import cmp_to_key

import config as skill_config
from errors import ChangelogError
from util import rust_lines

CATEGORIES = ("bugfix", "optimized", "feature", "refactor")
CATEGORY_HEADINGS = {
    "bugfix": "Bugfix",
    "optimized": "Optimized",
    "feature": "Feature",
    "refactor": "Refactor",
}


@dataclass(frozen=True)
class Category:
    key: str

    @classmethod
    def from_heading(cls, text: str) -> "Category | None":
        lowered = text.strip().lower()
        for key in CATEGORIES:
            if key == lowered:
                return cls(key)
        return None

    @classmethod
    def from_draft(cls, text: str) -> "Category":
        category = cls.from_heading(text)
        if category is None:
            raise ChangelogError(
                f"`{text.strip()}` is not a category: use bugfix, optimized, feature, or refactor"
            )
        return category

    @property
    def heading(self) -> str:
        return CATEGORY_HEADINGS[self.key]

    @property
    def order(self) -> int:
        return CATEGORIES.index(self.key)


def slug(text: str) -> str:
    out: list[str] = []
    for character in text:
        if character.isalnum() or character in " -_":
            out.append(character.lower())
    return "".join(out).replace(" ", "-")


def compare_scopes(left: list[str], right: list[str]) -> int:
    for left_word, right_word in zip(left, right):
        left_lower = left_word.lower()
        right_lower = right_word.lower()
        if left_lower != right_lower:
            return -1 if left_lower < right_lower else 1
        if left_word != right_word:
            return -1 if left_word < right_word else 1
    if len(left) != len(right):
        return -1 if len(left) < len(right) else 1
    return 0


def paragraphs(body: list[str]) -> list[str]:
    result: list[str] = []
    current: list[str] = []
    for line in body:
        if not line.strip():
            if current:
                result.append("\n".join(current))
                current = []
        else:
            current.append(line)
    if current:
        result.append("\n".join(current))
    return result


BREAKING_MARKERS = (
    "**\\[BREAKING!\\]**",
    "**[BREAKING!]**",
    "\\[BREAKING!\\]",
    "[BREAKING!]",
)


def strip_breaking(rest: str) -> tuple[bool, str]:
    for marker in BREAKING_MARKERS:
        if rest.startswith(marker):
            return True, rest[len(marker) :].lstrip()
    return False, rest


def parse_scopes(rest: str) -> tuple[list[str], str]:
    scopes: list[str] = []
    while True:
        trimmed = rest.lstrip()
        if not trimmed.startswith("[`"):
            break
        after_open = trimmed[2:]
        end = after_open.find("`]")
        if end < 0:
            break
        scope = after_open[:end]
        if not scope or any(character in "[]`" or character.isspace() for character in scope):
            break
        scopes.append(scope)
        rest = after_open[end + 2 :]
    return scopes, rest


@dataclass
class Entry:
    breaking: bool = False
    scopes: list[str] = field(default_factory=list)
    summary: str = ""
    body: list[str] = field(default_factory=list)
    heading_level: int = 0
    number: int = 0

    @classmethod
    def from_heading(cls, text: str, heading_level: int) -> "Entry | None":
        digits = 0
        while digits < len(text) and text[digits].isascii() and text[digits].isdigit():
            digits += 1
        if digits == 0:
            return None
        number = int(text[:digits])
        rest = text[digits:]
        if not rest.startswith("."):
            return None
        rest = rest[1:]
        if rest:
            if not rest.startswith(" "):
                return None
            rest = rest[1:]
        rest = rest.lstrip()
        breaking, rest = strip_breaking(rest)
        scopes, rest = parse_scopes(rest)
        return cls(
            breaking=breaking,
            scopes=scopes,
            summary=rest.strip(),
            body=[],
            heading_level=heading_level,
            number=number,
        )

    def title(self) -> str:
        parts: list[str] = []
        if self.breaking:
            parts.append("**\\[BREAKING!\\]**")
        for scope in self.scopes:
            parts.append(f"[`{scope}`]")
        if self.summary:
            parts.append(self.summary)
        return " ".join(parts)

    def anchor(self) -> str:
        return slug(f"{self.number}. {self.title()}")

    def render(self, number: int) -> str:
        title = f"{'#' * self.heading_level} {number}."
        rest = self.title()
        if rest:
            title += f" {rest}"
        body = "\n".join(self.body).strip()
        if not body:
            return title
        return f"{title}\n\n{body}"

    def same_identity(self, other: "Entry") -> bool:
        return (
            self.breaking == other.breaking
            and self.scopes == other.scopes
            and self.summary == other.summary
        )

    def merge_body(self, other: "Entry") -> None:
        ours = paragraphs(self.body)
        theirs = paragraphs(other.body)
        if ours == theirs:
            return
        for paragraph in theirs:
            if paragraph not in ours:
                ours.append(paragraph)
        self.body = rust_lines("\n\n".join(ours))


def compare_entries(left: Entry, right: Entry) -> int:
    if left.breaking != right.breaking:
        return -1 if left.breaking else 1
    order = compare_scopes(left.scopes, right.scopes)
    if order:
        return order
    left_lower = left.summary.lower()
    right_lower = right.summary.lower()
    if left_lower != right_lower:
        return -1 if left_lower < right_lower else 1
    if left.summary != right.summary:
        return -1 if left.summary < right.summary else 1
    return 0


ENTRY_KEY = cmp_to_key(compare_entries)


@dataclass
class Slugs:
    seen: dict[str, int] = field(default_factory=dict)

    def take(self, base: str) -> str:
        count = self.seen.get(base, 0)
        anchor = base if count == 0 else f"{base}-{count}"
        self.seen[base] = count + 1
        return anchor


def heading(line: str) -> tuple[int, str] | None:
    trimmed = line.strip()
    level = 0
    while level < len(trimmed) and trimmed[level] == "#":
        level += 1
    if level == 0:
        return None
    rest = trimmed[level:]
    if not rest.startswith(" "):
        return None
    text = rest[1:].strip()
    if not text:
        return None
    return level, text


def is_iso_date(text: str) -> bool:
    if not text.isascii() or len(text) != 10:
        return False
    if text[4] != "-" or text[7] != "-":
        return False
    if not (text[:4].isdigit() and text[5:7].isdigit() and text[8:].isdigit()):
        return False
    month = int(text[5:7])
    day = int(text[8:])
    return 1 <= month <= 12 and 1 <= day <= 31


def version_heading(line: str) -> tuple[int, str, str] | None:
    parsed = heading(line)
    if parsed is None:
        return None
    level, text = parsed
    close = text.rfind(")")
    if close < 0 or close + 1 != len(text):
        return None
    open_index = text.rfind("(", 0, close)
    if open_index < 0:
        return None
    version = text[:open_index].strip()
    if not version:
        return None
    status = text[open_index + 1 : close]
    if status.lower() == "unreleased":
        return level, version, "Unreleased"
    if is_iso_date(status):
        return level, version, status
    return None


@dataclass
class Version:
    level: int
    version: str
    status: str
    body: list[str] = field(default_factory=list)

    def heading(self) -> str:
        return f"{'#' * self.level} {self.version} ({self.status})"


@dataclass
class CategorySection:
    category: Category
    level: int
    intro: list[str] = field(default_factory=list)
    entries: list[Entry] = field(default_factory=list)
    outro: list[str] = field(default_factory=list)

    def add_entry(self, entry: Entry) -> None:
        entry_level = self.entries[0].heading_level if self.entries else self.level + 1
        entry.heading_level = entry_level
        self.entries.append(entry)
        self.sort_entries()

    def merge_entries(self) -> None:
        merged: list[Entry] = []
        for entry in self.entries:
            existing = next((item for item in merged if item.same_identity(entry)), None)
            if existing is not None:
                existing.merge_body(entry)
                if entry.heading_level < existing.heading_level:
                    existing.heading_level = entry.heading_level
            else:
                merged.append(entry)
        self.entries = merged

    def sort_entries(self) -> None:
        self.entries.sort(key=ENTRY_KEY)

    def render(self) -> str:
        blocks = [f"{'#' * self.level} {self.category.heading}"]
        intro = "\n".join(self.intro)
        if intro.strip():
            blocks.append(intro.strip())
        for index, entry in enumerate(self.entries):
            blocks.append(entry.render(index + 1))
        outro = "\n".join(self.outro)
        if outro.strip():
            blocks.append(outro.strip())
        return "\n\n".join(blocks)

    def render_summary(self, path: str, slugs: Slugs) -> str:
        blocks = [f"{'#' * self.level} {self.category.heading}"]
        intro = "\n".join(self.intro)
        if intro.strip():
            blocks.append(intro.strip())
        if self.entries:
            lines = []
            for entry in self.entries:
                anchor = slugs.take(entry.anchor())
                lines.append(f"{entry.number}. {entry.title()}. [See details]({path}#{anchor})")
            blocks.append("\n".join(lines))
        outro = "\n".join(self.outro)
        if outro.strip():
            blocks.append(outro.strip())
        return "\n\n".join(blocks)


def parse_category(segment: list[str], category: Category, level: int) -> CategorySection:
    levels: list[int] = []
    for line in segment:
        parsed = heading(line)
        if parsed is None:
            continue
        heading_level, text = parsed
        if heading_level > level and Entry.from_heading(text, heading_level) is not None:
            levels.append(heading_level)
    entry_level = min(levels) if levels else level + 1

    section = CategorySection(category=category, level=level)
    current: Entry | None = None
    stopped = False

    for line in segment[1:]:
        if not stopped:
            parsed = heading(line)
            if parsed is not None:
                heading_level, text = parsed
                if heading_level == entry_level:
                    entry = Entry.from_heading(text, heading_level)
                    if entry is not None:
                        if current is not None:
                            section.entries.append(current)
                        current = entry
                        continue
                    stopped = True
                elif heading_level <= level:
                    stopped = True
        if stopped:
            if current is not None:
                section.entries.append(current)
                current = None
            section.outro.append(line)
        elif current is not None:
            current.body.append(line)
        else:
            section.intro.append(line)

    if current is not None:
        section.entries.append(current)
    return section


@dataclass
class VersionBody:
    version_level: int
    intro: list[str] = field(default_factory=list)
    categories: list[CategorySection] = field(default_factory=list)
    outro: list[str] = field(default_factory=list)

    @classmethod
    def parse(cls, lines: list[str], version_level: int) -> "VersionBody":
        body = cls(version_level=version_level)
        index = 0

        while index < len(lines):
            parsed = heading(lines[index])
            if parsed is not None:
                level, text = parsed
                if level > version_level and Category.from_heading(text) is not None:
                    break
            body.intro.append(lines[index])
            index += 1

        if index == len(lines):
            return body

        first = heading(lines[index])
        category_level = first[0] if first is not None else version_level + 1

        while index < len(lines):
            parsed = heading(lines[index])
            if parsed is None:
                body.outro.append(lines[index])
                index += 1
                continue
            level, text = parsed
            category = Category.from_heading(text)
            if category is None:
                body.outro.append(lines[index])
                index += 1
                continue
            if level != category_level:
                body.outro.append(lines[index])
                index += 1
                continue

            start = index
            index += 1
            while index < len(lines):
                next_parsed = heading(lines[index])
                if next_parsed is not None:
                    next_level, next_text = next_parsed
                    if next_level == category_level and Category.from_heading(next_text) is not None:
                        break
                index += 1

            body.categories.append(parse_category(lines[start:index], category, level))

        return body

    def add_entry(self, category: Category, entry: Entry) -> None:
        index = next(
            (i for i, section in enumerate(self.categories) if section.category == category),
            None,
        )
        if index is None:
            level = self.categories[0].level if self.categories else self.version_level + 1
            self.categories.append(CategorySection(category=category, level=level))
            index = len(self.categories) - 1
        self.categories[index].add_entry(entry)
        self.categories.sort(key=lambda section: section.category.order)

    def merge_categories(self) -> None:
        categories: list[CategorySection] = []
        for section in self.categories:
            existing = next(
                (item for item in categories if item.category == section.category),
                None,
            )
            if existing is not None:
                existing.intro.extend(section.intro)
                existing.outro.extend(section.outro)
                existing.entries.extend(section.entries)
            else:
                categories.append(section)
        for section in categories:
            section.merge_entries()
        self.categories = categories

    def sort(self) -> None:
        self.categories.sort(key=lambda section: section.category.order)
        for section in self.categories:
            section.sort_entries()

    def render(self) -> str:
        blocks: list[str] = []
        intro = "\n".join(self.intro)
        if intro.strip():
            blocks.append(intro.strip())
        categories = sorted(self.categories, key=lambda section: section.category.order)
        for section in categories:
            section_intro = "\n".join(section.intro)
            section_outro = "\n".join(section.outro)
            if not section.entries and not section_intro.strip() and not section_outro.strip():
                continue
            blocks.append(section.render())
        outro = "\n".join(self.outro)
        if outro.strip():
            blocks.append(outro.strip())
        return "\n\n".join(blocks)

    def render_summary(self, path: str, slugs: Slugs) -> str:
        blocks: list[str] = []
        intro = "\n".join(self.intro)
        if intro.strip():
            blocks.append(intro.strip())
        categories = sorted(self.categories, key=lambda section: section.category.order)
        for section in categories:
            section_intro = "\n".join(section.intro)
            section_outro = "\n".join(section.outro)
            if not section.entries and not section_intro.strip() and not section_outro.strip():
                continue
            blocks.append(section.render_summary(path, slugs))
        outro = "\n".join(self.outro)
        if outro.strip():
            blocks.append(outro.strip())
        return "\n\n".join(blocks)


@dataclass
class Document:
    before: list[str] = field(default_factory=list)
    versions: list[Version] = field(default_factory=list)

    @classmethod
    def parse(cls, text: str) -> "Document":
        before: list[str] = []
        versions: list[Version] = []
        for raw in rust_lines(text):
            line = raw.rstrip()
            parsed = version_heading(line)
            if parsed is not None and (not versions or parsed[0] <= versions[-1].level):
                level, version, status = parsed
                versions.append(Version(level=level, version=version, status=status))
                continue
            if versions:
                versions[-1].body.append(line)
            else:
                before.append(line)
        return cls(before=before, versions=versions)

    def render(self) -> str:
        blocks: list[str] = []
        before = "\n".join(self.before)
        if before.strip():
            blocks.append(before.strip())
        for version in self.versions:
            block = version.heading()
            body = "\n".join(version.body).strip()
            if body:
                block += f"\n\n{body}"
            blocks.append(block)
        if not blocks:
            return ""
        return "\n\n".join(blocks) + "\n"

    def render_summary(self, path: str) -> str:
        blocks: list[str] = []
        before = "\n".join(self.before)
        if before.strip():
            blocks.append(before.strip())
        slugs = Slugs()
        for version in self.versions:
            block = version.heading()
            body = VersionBody.parse(version.body, version.level).render_summary(path, slugs)
            if body.strip():
                block += f"\n\n{body.strip()}"
            blocks.append(block)
        if not blocks:
            return ""
        return "\n\n".join(blocks) + "\n"

    def add_entry(self, version: str, category: Category, entry: Entry) -> None:
        index = self.ensure_unreleased(version)
        level = self.versions[index].level
        body = VersionBody.parse(self.versions[index].body, level)
        body.add_entry(category, entry)
        body.sort()
        self.versions[index].body = rust_lines(body.render())

    def ensure_unreleased(self, version: str) -> int:
        for index, current in enumerate(self.versions):
            if current.version == version:
                if current.status == "Unreleased":
                    return index
                raise ChangelogError(
                    f"`{version}` is already archived and cannot be written to; "
                    "set the next version with `set-version <VERSION>`"
                )
        for current in self.versions:
            if current.status == "Unreleased":
                raise ChangelogError(
                    f"`{skill_config.DETAILS}` still has `{current.version}` unreleased, but the workspace "
                    f"is at `{version}`; run `archive` to seal it, then write again"
                )
        level = self.versions[0].level if self.versions else 1
        self.versions.insert(0, Version(level=level, version=version, status="Unreleased"))
        return 0

    def normalize(self) -> None:
        versions: list[Version] = []
        for version in self.versions:
            existing = next(
                (
                    current
                    for current in versions
                    if current.version == version.version and current.status == version.status
                ),
                None,
            )
            if existing is not None:
                existing.body.extend(version.body)
            else:
                versions.append(version)
        for version in versions:
            body = VersionBody.parse(version.body, version.level)
            body.merge_categories()
            body.sort()
            version.body = rust_lines(body.render())
        self.versions = versions

    def archive_newest(self, date: str) -> str:
        index = next(
            (i for i, version in enumerate(self.versions) if version.status == "Unreleased"),
            None,
        )
        if index is None:
            raise ChangelogError(f"`{skill_config.DETAILS}` has no `(Unreleased)` section to archive")
        version = self.versions[index].version
        level = self.versions[index].level
        body = VersionBody.parse(self.versions[index].body, level)
        body.sort()
        self.versions[index].body = rust_lines(body.render())
        self.versions[index].status = date
        return version
