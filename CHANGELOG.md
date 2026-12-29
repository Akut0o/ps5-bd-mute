# Changelog

## v2.0.0 — 2026-12-29

SDK migration, safety fixes, and daemon features. This release has been built
with the pinned SDK. It has **not** been run on a console in this change.

### SDK

- Ported from the previous `/opt/ps5-payload-sdk` + `prospero-clang` Makefile
  to a pinned [ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk)
  commit `ca939c8d983adfce23df9d58d803695452424e3b`.
- That commit is current `master` as of 2026-12-27. It includes kernel offsets
  for firmware 14.00, 14.10, 14.20, 14.22, 14.23, 14.40 and 14.42.
- Tagged release [v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50)
  documents offsets only through 14.22. 14.23 / 14.40 / 14.42 landed later on
  `master` and are not in a tagged SDK release yet.

### Safety and bug fixes

- Never auto-mute while a disc is inserted, disc state is unknown, or the
  running title matches the inserted disc.
- Refuse remote `BD_OFF` while a disc is present unless
  `allow_mute_with_disc=1`.
- Restore drive power on game exit, rest/suspend, daemon stop, and crash
  signals (`SIGSEGV`, `SIGABRT`, `SIGBUS`, `SIGILL`).
- Single-instance lock (`/data/bd-mute/bd-mute.lock`).
- TCP clients now have receive/send timeouts so a stuck client cannot block
  shutdown.
- `STATUS` replies no longer use unbounded `strcat`.
- Drive power is no longer recorded as changed when the control call fails.
- Exclusion list reload is configuration-based and logged.
- Firmware is checked at start. Unsupported values exit with a log line and
  toast when `main()` is reached. Firmwares unknown to the SDK CRT still stop
  before `main()`.

### Features

- Config file `/data/bd-mute/config.ini` with defaults written on first start.
- Per-title blacklist and whitelist.
- Configurable delay after game start, optional idle timer, restore debounce.
- Silent notification mode.
- Leveled logs with timestamp, title ID, action, size-based rotation.
- Optional HTTP API on port 9034, off by default.
- Legacy TCP port 9033 kept for v1.1.1 clients.
- Legacy files `/data/bd_mute_exclude.txt` and `/data/bd_mute_enabled` still
  honoured.

### Behaviour changes

- Default policy no longer powers the drive down just because a `CUSA`/`PPSA`
  title is running. A disc in the drive keeps the drive powered.
- v1 `force_off` after `/data/bd_mute_enabled` is mapped to `boot_mute` plus
  `keep_off_when_idle`. Disc presence still restores the drive.

## v1.1.1 — 2026-10-12

- TCP control on port 9033.
- Title-ID exclusion list.
- Optional boot-time mute file.

## v1.0.2 — 2026-10-11

- Initial release.
