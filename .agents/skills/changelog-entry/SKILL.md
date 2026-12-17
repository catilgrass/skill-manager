---
name: changelog-entry
description: Record a change to the project's shipped content in `CHANGELOG-DETAILS.md` with the bundled `scripts/changelog.py`, and decide whether the current version already covers it. `CHANGELOG.md` is the summary generated from those details. Use after finishing a change to shipped code, or when the user asks for a changelog entry, a release note, or how to fill `__CHANGELOG_DRAFT.md`. Do not use for tooling, docs-only, comment-only, formatting-only or test-only changes.
---

# Writing a Changelog Entry

A project keeps its changelog in two files. `CHANGELOG-DETAILS.md` at the repository root is the
one a person or agent writes: every version, category and entry with its body. `CHANGELOG.md` at
the repository root is generated from it in the same run that changes the details, with the same title, versions
and categories, each entry a list item linked to its paragraph in the details. The summary is
never written by hand. The names in this guide are the defaults; the paths the editor uses come
from `scripts/config.py`.

Run the bundled editor from the repository root as
`python3 <skill>/scripts/changelog.py <COMMAND>`, where `<skill>` is the directory holding this
`SKILL.md`, normally `.agents/skills/changelog-entry`.

Commands:

- `get-version` prints the project version; exit 10 when it is absent.
- `write-reset` creates or resets `__CHANGELOG_DRAFT.md`.
- `write` merges the draft into the current version's `(Unreleased)` section and regenerates
  `CHANGELOG.md`, consuming the draft.
- `render-summary` regenerates `CHANGELOG.md` from the details after a hand edit of a title, a
  scope or the breaking flag.
- `archive` dates and seals the newest `(Unreleased)` section.
- `set-version <VERSION>` moves the project version through `scripts/version.py`.
- `solve-conflict` repairs merge or rebase conflict markers in the details, keeps both sides, and
  re-typesets entries and summary.
- `--allow-dirty` goes on where a command rewrites a file that already has changes.

## When an entry is required

A change that touches what the project ships, meaning its behavior, command line, file formats,
protocol, storage, performance or compatibility, is recorded in the changelog. That is the shipped
source tree, the directories a user of the project receives.

A tooling change (`dev/`, build scripts, CI, harnesses), a documentation change, a comment-only or
formatting-only change, or a test-only change does not need an entry: nothing a user receives
changed. A test that accompanies a content change does not get an entry of its own; the content
change does.

`refactor` is a category, so an internal reshuffle of in-scope code is recorded even when a user
would not notice it. Use `bugfix` when something was wrong, `optimized` when it works better,
`feature` when it is new, and `refactor` when the shape changed without changing what it is. If a
change sits on the boundary, ask the user rather than guessing.

## The version boundary: introduced here, or earlier

A version is one delivery, and what changes inside something this version introduced is part of
that introduction. A user of the version cannot tell "the feature" from "the feature and the two
fixes it took": the entry already says what the version ships, and a second entry would only
repeat it. What changes inside something an earlier version introduced is a change a user
receives, and is recorded even when it is small.

Decide which side the changed unit stands on before writing anything:

1. Run `python3 <skill>/scripts/changelog.py get-version` to state the current project version.
2. Find that version's `# <version> (Unreleased)` section in the details. With none, nothing was
   introduced by this version: write a draft.
3. Compare the entries there with the scope the change would carry (see below). An entry covers
   the unit when its scope is a prefix of the change's scope, so one entry for
   `["modules", "storage"]` covers `["modules", "storage", "config"]`.

| the `(Unreleased)` section                                    | what to do                       |
| ------------------------------------------------------------- | -------------------------------- |
| an entry introduced the unit in this version                  | amend that entry; write no draft |
| the unit appears only under dated versions, or nowhere at all | write a draft                    |

Amending is a hand edit of that entry's body in `CHANGELOG-DETAILS.md`: no `write-reset`, no
draft, no `write`. Leave the numbering and the order to the tool, which rewrites both on the next
`write` or `archive`; extend the body to say what the version now ships. The summary names each
entry and links to it, so a body-only amendment leaves `CHANGELOG.md` as it is. A hand edit that
changes a title, a scope or the breaking flag is different: run `render-summary` after it so the
summary and its links match the details.

Inside the current version, the category earns no separate entry either: a `bugfix`, an
`optimized` or a `refactor` of what this version introduced is still that introduction. Such a
change cannot be `breaking`: the version has not reached a caller and cannot break one; `breaking`
marks an incompatibility with a version that shipped.

The other direction is an entry: a change to a unit some earlier version introduced is recorded
even when it is a one-line `bugfix` or `optimized`, because that earlier entry already shipped and
cannot be corrected. A change that touches both a unit this version introduced and a unit it did
not is two changes: amend the entry for the first and write a draft for the second.

If the change adds something the introduction entry does not claim, a new capability rather than
a corrected or quicker one, it may deserve an entry of its own; ask the user rather than guessing.

## Scope: the directory, broadest first

The `scope` is the path to the changed unit, primary scope first. It follows the directory tree,
not a free-form tag or a file extension.

| change                            | scope                              |
| --------------------------------- | ---------------------------------- |
| `app/cli/sync`, a command         | `["app", "cli", "sync"]`           |
| `app/desktop/Theme`, the theme    | `["app", "desktop", "Theme"]`      |
| `modules/storage`, a file or area | `["modules", "storage", "config"]` |
| `utils/colors`, colour handling   | `["utils", "colors", "format"]`    |
| root `src/ownership.rs`           | `["src", "ownership"]`             |
| `packages/picker/arg`             | `["packages", "picker", "arg"]`    |

The first element is the top-level directory or layer (`app`, `modules`, `utils`, `src`,
`packages`). The second is the program, package or module as it is named, not the directory
spelling where the two differ. The rest are the areas within it, in directory order. A plugin
under `app/plugins` may go one level deeper: `["app", "plugins", "terminal"]`.

One entry carries one hierarchy. A change that spans several areas takes their deepest common
scope, with the rest said in the body; do not put two unrelated paths in one `scope` list. If the
common scope would be so broad that it says nothing (`["app"]`), split the change into several
entries.

The order matters: within a category, `write` and `archive` put breaking entries first, then sort
by this hierarchy level by level, then by summary. Choosing the scope is choosing where the entry
will be read.

## Writing the entry

`write` and `archive` replace `CHANGELOG-DETAILS.md` and `CHANGELOG.md` whole, so neither of
those two may have changes of its own unless `--allow-dirty` is given. A change to any other path
does not block the run. The normal order is:

1. Commit the content change.
2. Run `python3 <skill>/scripts/changelog.py write-reset` to create or reset `__CHANGELOG_DRAFT.md`.
3. Fill the draft.
4. Run `python3 <skill>/scripts/changelog.py write` to merge it into the current version's
   `(Unreleased)` section and regenerate `CHANGELOG.md` from it.
5. Review both files and commit them.

A content change elsewhere in the tree does not have to be committed first. If the details or the
summary has a change of its own, the run needs `--allow-dirty`; ask before using it. If either file
is new and still untracked, commit it first: an untracked changelog file is a change of its own. The
draft, backup and rewrite files are not among the paths a command rewrites, so they never block a
run.

`write` consumes the draft. For a second entry, run `write-reset` again: one draft is one entry,
not one commit.

### The draft

```markdown
---
summary: Fix the blocking read in sync
category: bugfix
scope: ["app", "cli", "sync"]
breaking: false
---

The `sync` command no longer blocks when the server answers before the reader is ready. The
stream is drained on a worker instead of the caller's thread.
```

- `summary` is one line, no trailing period, no markdown link; it becomes the entry's title after
  the scope.
- `category` is `bugfix`, `optimized`, `feature`, or `refactor`.
- `scope` is the hierarchy above. It may be a list or one string; the list is preferred because it
  states the levels.
- `breaking` marks an incompatible change. It is the only signal: the category says what kind of
  change it is, not whether a caller breaks.
- The body says what changed and why. For a breaking change it also says what a caller or a
  repository has to do; that is the part readers search for.

The details are written in English, like the rest of the tree's documentation.

### Categories

| category    | what it says                                  |
| ----------- | --------------------------------------------- |
| `bugfix`    | something was wrong and is now right          |
| `optimized` | it works better: faster, smaller, less memory |
| `feature`   | something new is available                    |
| `refactor`  | the shape changed; what it is did not         |

`breaking` is not a category. Choose the category that says what kind of change it is, and set
`breaking: true` separately when the change is incompatible with what callers had.

A change that does several of these is several entries.

## Releasing

A tag is published with the version's own section of `CHANGELOG.md` as the release body, its links
made absolute at the tagged commit. Archive the version with `archive` and commit both changelog
files before tagging: the release is refused when the section is missing or still marked
`(Unreleased)`. If the details were edited by hand after the archive, run `render-summary` and
commit `CHANGELOG.md` too.

When a merge or rebase leaves conflict markers in `CHANGELOG-DETAILS.md`, run `solve-conflict`
instead of resolving by hand: it keeps both sides, folds duplicate headings, renumbers entries and
regenerates the summary.

## What not to do

- Do not run `archive` for an ordinary change. It dates and seals the newest `(Unreleased)` section,
  usually just before a release, and a sealed version cannot be written to again.
- Do not run `set-version` to record a change. It moves the project version; it is a release step.
- Do not hand-edit `CHANGELOG.md`: it is generated from the details; run `render-summary` to
  refresh it. Do not hand-edit the order or the numbers in `CHANGELOG-DETAILS.md` either; `write`
  and `archive` reorder entries and renumber them from 1.
- Do not put a tooling or docs-only change in the changelog. If the user explicitly asks for one,
  confirm that the change really is in scope first; the rule is the shipped content, not the
  tooling that builds it.
