# 0.1.0 (Unreleased)

## Feature

### 1. [`src`] [`main`] Add Skills Manager desktop app

Skills Manager lists skill folders from `%USERPROFILE%\.agents\skills` and `%USERPROFILE%\.agents\disabled-skills` in two scrollable panels. Switches and renames are queued in memory and written on Apply; every move copies the folder to a staging directory first, renames it into place and only then deletes the source. An MSI installer adds the executable and a Start Menu shortcut for the current user.
