# changelog-skill

An agent skill that keeps `CHANGELOG-DETAILS.md` and generates `CHANGELOG.md` from it, with the editor written in Python.

Web page: https://catilgrass.github.io/changelog-skill/

## Install

Installs into `.agents/skills/changelog-entry` in the current directory.

Linux and macOS:

```sh
curl -fsSL https://catilgrass.github.io/changelog-skill/install.sh | sh
```

Windows PowerShell:

```powershell
iwr -useb https://catilgrass.github.io/changelog-skill/install.ps1 | iex
```

`wget -qO-` works in place of `curl -fsSL`. The installer asks before updating an existing install; pass `--yes` (or `-Yes`) to skip the prompt. Update mode overwrites the fixed files and keeps the editable files (`scripts/config.py`, `scripts/version.py`), and removes the template notice from `SKILL.md` when the installed copy already had it removed.

## Install with an agent

Copy this sentence to your agent:

```text
Install the `changelog-entry skill` from https://github.com/catilgrass/changelog-skill into the current project, then stop and ask me directly for the version source and confirm the file names, and wire scripts/config.py and scripts/version.py according to my answers, and delete the Template Notice in SKILL.md.
```

## Usage

The skill is installed as `changelog-entry`. Before formal use, adapt the editable files only: wire `get_version` and `set_version` in `scripts/version.py`, set the file names in `scripts/config.py`, then delete the template notice comment in `SKILL.md`. The other Python modules are fixed and are replaced on update.

It keeps two files:

- `CHANGELOG-DETAILS.md`: written by hand or by the agent through the script.
- `CHANGELOG.md`: generated from the details, never edited by hand.

```sh
python3 .agents/skills/changelog-entry/scripts/changelog.py --help

python3 .agents/skills/changelog-entry/scripts/changelog.py get-version
python3 .agents/skills/changelog-entry/scripts/changelog.py write-reset
python3 .agents/skills/changelog-entry/scripts/changelog.py write
python3 .agents/skills/changelog-entry/scripts/changelog.py render-summary
python3 .agents/skills/changelog-entry/scripts/changelog.py archive
python3 .agents/skills/changelog-entry/scripts/changelog.py solve-conflict
python3 .agents/skills/changelog-entry/scripts/changelog.py set-version <VERSION>
```

`--allow-dirty` lets a command rewrite changelog files that already have changes.

## Test

```sh
python3 -m unittest discover -s tests -v
```

## License

MIT
