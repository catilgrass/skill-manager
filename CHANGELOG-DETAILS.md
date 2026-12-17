# 0.2.0 (2026-12-17)

## Bugfix

### 1. [`src`] [`main`] Confirm closing with pending changes

Closing the window while switches, renames or description edits are pending now asks whether to discard them instead of dropping the pending changes silently.

## Optimized

### 1. [`src`] [`main`] Use a 400x450 default window size

The main window opens at 400x450 and can be resized down to 320x300.

## Feature

### 1. [`src`] [`main`] Show and edit skill descriptions

Each list row shows the description from the skill's `SKILL.md` on a second line, clipped to one line and shown as `No description` when missing. The edit dialog changes both the folder name and the description; a description edit is written to the staged `SKILL.md` copy before the folder is applied.

# 0.1.0 (2026-12-17)

## Feature

### 1. [`src`] [`main`] Add Skills Manager desktop app

Skills Manager lists skill folders from `%USERPROFILE%\.agents\skills` and `%USERPROFILE%\.agents\disabled-skills` in two scrollable panels. Switches and renames are queued in memory and written on Apply; every move copies the folder to a staging directory first, renames it into place and only then deletes the source. An MSI installer adds the executable and a Start Menu shortcut for the current user.
