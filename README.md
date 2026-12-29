<p align="center">
  <img width="100%" alt="PS5 BD-Mute Daemon Banner" src="https://github.com/user-attachments/assets/78816a49-8f7f-43f5-ad27-f98e1c00dff6" />
</p>

# PS5 BD-Mute Daemon

A background payload for jailbroken PS5 consoles that powers the Blu-ray drive
down while a **digital** game is running, then turns the drive back on when the
game exits. The goal is less drive noise and lower idle power on a disc-model
console.

**Current version: v2.0.1**

This tree builds. It has **not** been run on a PS5 in this change. Treat every
firmware row below as *expected from the SDK*, not as hardware-verified.

## Why this exists

Some disc installs still need the original disc in the drive to launch. Leaving
the drive spinning for a whole session is noisy. BD-Mute watches running title
IDs and the optical drive, and only cuts drive power when that looks safe.

v2 changes the default: **if a disc is inserted, the drive stays on**. That is
intentional. Powering the drive down under a disc-backed game can crash the
title.

## Features

- Automatic mute for running `CUSA` / `PPSA` titles, with a configurable delay
  after game start.
- Disc guard: never auto-mute when a disc is present, when disc state cannot be
  confirmed, or when the running title matches the inserted disc.
- Per-title blacklist and whitelist in `/data/bd-mute/config.ini`.
- Firmware check at start, with a log line and toast when `main()` is reached.
- Drive restore on game exit, disc insert, rest/suspend, daemon stop, and crash
  signals.
- Optional idle timer for the home screen (off by default).
- PS5 toast notifications, with a silent mode.
- Leveled log file with timestamp, title ID, action, and rotation.
- Legacy TCP control on port **9033**.
- Optional HTTP API on port **9034**, **off by default**.
- Single-instance lock and clean stop on `SIGINT` / `SIGTERM` / TCP `QUIT`.

## Firmware compatibility

BD-Mute does not ship its own kernel offsets. The payload SDK CRT looks up the
console firmware **before** `main()`. If that firmware is missing from the SDK
table, the process stops with `ENOSYS` and this daemon never gets a chance to
print its own unsupported-firmware message.

The SDK used for this release is pinned in the Makefile:

| Item | Value |
| --- | --- |
| SDK | [ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk) by John Törnblom |
| Pin | `ca939c8d983adfce23df9d58d803695452424e3b` (`master`, 2026-12-27) |
| Why this pin | Latest tagged release [v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50) documents 14.00–14.22 only. `master` adds [14.23](https://github.com/ps5-payload-dev/sdk/commit/6dfb63e80473652badecb1bbe56897a884fd0733), [14.40](https://github.com/ps5-payload-dev/sdk/commit/d981b98252c527df2e45a91a643a50d6df5a7f84) and [14.42](https://github.com/ps5-payload-dev/sdk/commit/dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0), plus later CRT fixes. |
| Loaders | [elfldr](https://github.com/ps5-payload-dev/elfldr) on port 9021 is the SDK's documented loader. Current 14.xx chains also use kstuff-ng / kstuff-14xx and, on some setups, etaHEN. |

| Firmware | SDK CRT can start the payload | BD-Mute v2 on hardware |
| --- | --- | --- |
| SDK-listed 1.00–13.60 | Yes, according to the pinned CRT table | Expected, **not verified here** |
| 14.00, 14.10, 14.20, 14.22 | Yes, in tagged SDK v0.50 and in this pin | Expected, **not verified here** |
| 14.23, 14.40, 14.42 | Yes, in this pin only; **not** in tagged v0.50 | Expected, **not verified here** |
| Any other 14.xx (for example a future 14.50) | No. CRT returns `ENOSYS` before `main()` | Unsupported until the SDK adds offsets |
| Firmwares absent from the SDK table | No | Unsupported |

Jailbreak availability is separate from SDK offsets. A firmware can be in the
SDK table and still need a working loader for that firmware. As of late
December 2026 the public 14.xx chain in common use is
[ElNino](https://github.com/BreadJS/elnino) plus a 14.xx kstuff build such as
[kstuff-ng v1.06](https://github.com/EchoStretch/kstuff-ng/releases/tag/v1.06)
(`kstuff-14xx.elf`). Official etaHEN 2.5B is **not** a 14.xx solution; a
community 14.00/14.10 experiment exists and is not treated as supported here.

## What still needs a real console

Especially on a fat PS5 with a disc drive, and especially on 14.xx:

1. Payload starts from elfldr / the autoloader you actually use.
2. Digital game: drive powers down after the configured delay, and comes back
   on at the home screen.
3. Disc inserted, including a disc-required install: drive stays on, game does
   not crash.
4. Insert a disc while the drive is muted: drive comes back on.
5. Rest mode and wake: drive is on before suspend, and still usable after wake.
6. `kill` / TCP `QUIT`: drive is on afterwards.
7. Second launch is refused by the lock file.
8. Toasts, silent mode, log rotation.
9. TCP 9033 and, if enabled, HTTP 9034 from a LAN host / Home Assistant.
10. Firmware toast on a version the SDK does not know, if the loader still
    starts the ELF far enough to reach `main()`. On an unknown firmware the
    SDK CRT may exit first.

## Configuration

On first start the daemon creates `/data/bd-mute/config.ini` if it is missing.
A commented copy lives in [`config/config.ini.example`](config/config.ini.example).

```
/data/bd-mute/config.ini
/data/bd-mute/bd-mute.log
/data/bd-mute/bd-mute.lock
/data/bd-mute/bd-mute.pid
```

Important keys:

| Key | Default | Meaning |
| --- | --- | --- |
| `auto_mute` | `1` | Master switch for automatic mute |
| `delay_after_game_start_sec` | `15` | Wait after a game appears before mute |
| `idle_timer_sec` | `0` | Optional home-screen mute. `0` disables it |
| `never_mute_if_disc` | `1` | Keep the drive on while a disc is present. Unknown blocks mute only when both `/mnt/disc` and `/dev/cd0` cannot be read |
| `allow_mute_with_disc` | `0` | Override. Leave off unless you accept the crash risk |
| `whitelist_mode` | `0` | If `1`, only `[whitelist]` titles can trigger mute |
| `silent` | `0` | `1` disables toasts |
| `debug` | `0` | `1` enables debug log lines |
| `http_enable` | `0` | HTTP API, off by default |
| `tcp_port` | `9033` | Legacy text protocol |
| `http_port` | `9034` | HTTP API |

`[blacklist]` and `[whitelist]` take one title ID per line.

v1 files still work:

- `/data/bd_mute_exclude.txt` is merged into the blacklist.
- `/data/bd_mute_enabled` turns on `boot_mute` and `keep_off_when_idle`. Disc
  presence still restores the drive.

Reload after editing:

```
echo RELOAD | nc YOUR_PS5_IP 9033
```

## TCP commands (port 9033)

Same text protocol as v1.1.1, plus `PAUSE` / `RESUME`. The server has no
authentication. It binds to `0.0.0.0` by default so a PC on the LAN can reach
it. Change `tcp_bind` if you want a tighter bind.

| Command | Description |
| --- | --- |
| `ENABLE` / `RESUME` | Automatic mute on |
| `DISABLE` | Automatic mute off, drive forced on |
| `PAUSE` | Pause automatic mute without treating it as a full disable |
| `TOGGLE` | Switch automatic mute |
| `STATUS` | Current state |
| `BD_ON` | Force drive power on |
| `BD_OFF` | Force drive power off, refused while a disc is present unless `allow_mute_with_disc=1` |
| `RELOAD` | Reload `/data/bd-mute/config.ini` |
| `QUIT` | Restore the drive and stop |

```
echo STATUS | nc YOUR_PS5_IP 9033
```

## HTTP API (port 9034, off by default)

Enable it in `config.ini`:

```
[network]
http_enable = 1
http_port = 9034
http_bind = 0.0.0.0
```

No authentication. Intended for a trusted LAN, for example Home Assistant.

| Method | Path | Action |
| --- | --- | --- |
| `GET` | `/status` | JSON: active, paused, title ID, drive, disc |
| `GET`/`POST` | `/pause` | Pause automatic mute |
| `GET`/`POST` | `/resume` | Resume automatic mute |
| `GET`/`POST` | `/toggle` | Toggle automatic mute |
| `GET`/`POST` | `/bd/on` | Drive on |
| `GET`/`POST` | `/bd/off` | Drive off, same disc guard as TCP |
| `GET`/`POST` | `/reload` | Reload config |

```
curl http://YOUR_PS5_IP:9034/status
```

## Installation and autoload

A pre-built `bd-mute.elf` is in the repository. GitHub Actions also uploads the
ELF and its SHA-256.

Load it **after** the jailbreak, ELF loader, and (when you use it) kstuff:

1. Start the ELF loader for your firmware. Stock
   [elfldr](https://github.com/ps5-payload-dev/elfldr) listens on port **9021**.
2. Send the payload: `nc YOUR_PS5_IP 9021 < bd-mute.elf`
3. Confirm `/data/bd-mute/bd-mute.log` and a toast.

### Autoloader (`ps5_autoloader`)

Copy `bd-mute.elf` into `ps5_autoloader/` on USB or `/data/ps5_autoloader/`.
Add it **after** kstuff / the loader, for example:

```
kstuff.elf
!2000
bd-mute.elf
```

On 14.xx use the kstuff file that matches that firmware (`kstuff-14xx.elf` in
kstuff-ng v1.06). Do not load two kstuff payloads.

### Payload Manager

Upload `bd-mute.elf` to `/data/pldmgr/payloads` and start it from the web UI
(port 8084), or add `bd-mute.elf` to `/data/pldmgr/autoload.txt`. Keep kstuff,
elfldr and etaHEN out of that list if the main autoloader already starts them.

### etaHEN

etaHEN can send payloads, but official etaHEN builds are not a 14.xx jailbreak.
On firmwares where your etaHEN build actually runs, start BD-Mute after etaHEN
and kstuff are up. Do not treat etaHEN as required for this daemon.

### Stop

```
echo QUIT | nc YOUR_PS5_IP 9033
```

or `kill` the PID in `/data/bd-mute/bd-mute.pid`. The stop path turns the drive
back on.

## Logging

`/data/bd-mute/bd-mute.log`

Each line has a timestamp, level, current title ID, and message. When the file
passes `max_kb`, it rotates to `bd-mute.log.1` … `bd-mute.log.N`.

v2.0.1 writes an info line for every mute decision: title ID, disc state and
how it was determined, delay, commanded drive state, getter raw value, and the
reason mute was skipped. Send this file after a hardware test.

Set `debug = 1` in `config.ini` for extra poll details.

## Noise and power measurements (fat PS5)

Fill these in on hardware. Do **not** treat the blanks as results.

Console: fat PS5, disc drive present  
Firmware: ________  
Meter / dB method: ________  
Ambient: ________

| State | Drive power | Noise | Notes |
| --- | --- | --- | --- |
| Home screen, drive idle, BD-Mute off | _TBD_ | _TBD_ | |
| Home screen, BD-Mute idle timer fired | _TBD_ | _TBD_ | |
| Digital game, drive muted | _TBD_ | _TBD_ | |
| Digital game, drive left on | _TBD_ | _TBD_ | |
| Disc inserted, game running, drive kept on | _TBD_ | _TBD_ | |

## Build

Needs clang 18, lld 18, `llvm-config-18`, and `xxd`.

```
sudo scripts/install-sdk.sh
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
make clean all
make host-test
```

The Makefile pins SDK commit `ca939c8d983adfce23df9d58d803695452424e3b`.
`scripts/install-sdk.sh` checks out that commit before installing to
`/opt/ps5-payload-sdk`.

## Known issues

- After the drive comes back on, the disc icon can stay on screen for a few
  minutes until the system refreshes optical status.
- Disc detection while the drive is already powered down is best-effort
  (`/mnt/disc` only). That is why the default policy refuses to mute with a
  disc inserted in the first place.
- Rest-mode event-flag bits are taken from public homebrew practice on older
  firmwares. They are **not** verified on 14.xx. If the flags cannot be read,
  the daemon fails open and still restores the drive on exit.
- Game detection still uses the v1 `sysctl` process-list layout. If a future
  firmware changes that layout, titles may not be seen. That needs a console
  check on 14.xx.
- `sceKernelIccGetBDPowerState` polarity is taken from other homebrew. If the
  getter disagrees after a set, the log records a warning.

## Technical notes

- Drive power: `sceKernelIccControlBDPowerState`, state read back with
  `sceKernelIccGetBDPowerState` when that symbol exists.
- Game detection: `sysctl` process list + `sceKernelGetAppInfo`.
- Disc detection: `/mnt/disc` contents, then `/dev/cd0` + `CDIOREADTOCHEADER`
  while the drive is powered.
- Firmware: `kernel_get_fw_version()`, with
  `sceKernelGetProsperoSystemSwVersion` as fallback.
- Rest mode: `SceSystemStateMgrInfo` / `SceSystemStateMgrStatus` event flags.

## Author

- **Akut0**  
  [![Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/akut0)
