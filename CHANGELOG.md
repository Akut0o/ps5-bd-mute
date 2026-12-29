# Changelog

## v2.0.2 — 2026-12-29

The 13.42 retest showed `PPSA07925` running while `/mnt/disc` had files, so
v2.0.1 skipped mute with `reason=skip mute: disc present`. The owner confirmed
that disc game is supposed to mute after launch, which is what v1 did.

- Default `disc_guard` is `off`. After the delay, a running game mutes the
  drive even when a disc is inserted.
- `title` and `strict` remain available for a game that keeps reading the disc.
  A blacklist entry is the per-title option.
- The drive is turned back on when the game exits, on rest mode, and when the
  daemon stops, so the next disc game can start.
- Decision logs are written only when the state or reason changes. Debug mode
  adds a heartbeat at most every 60 seconds. The decision line includes the
  disc title when one was read.

## v2.0.1 — 2026-12-29

Hardware report on firmware 13.42: the payload started, but a game never
muted the drive.

- Disc query failures no longer count as "disc present" when `/mnt/disc` is
  readable and empty. v2.0.0 treated that unknown state as a disc and skipped
  mute forever.
- The mute state machine follows the last successful
  `sceKernelIccControlBDPowerState` command, matching v1. The getter is logged
  and is not allowed to mark the drive already off.
- A stuck `force_on` flag is cleared once the drive is on, so auto-mute can
  run again.
- Every decision is logged at info level. A skip reason is toasted once per
  reason change, unless silent mode is on.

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
