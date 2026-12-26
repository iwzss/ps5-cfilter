# Color Filter Standalone (`cfilter.elf`)

Standalone PS5 payload that applies the 11 color filter presets from VI-Patch / Leonida Enhanced Edition (LEE) to GTA VI (`PPSA38500`, version `01.002.001`) without enabling **Unlock hidden settings**.

This avoids the memory collision with LPZ-Framegen, which uses the eboot RO tail (`0x9EC8EC0..0x9ECA7AB`) where Unlock hidden settings places its menu rows.

## How it works

- Reads the game's timecycle modifier table and writes the 12-byte override slot (`idx`, `strength`, `on`) directly.
- Yields automatically if the game uses the override slot for its own effects, and restores the filter once the slot is free.
- Installs the LEE 1.1.0 anti-flash hook (`0xA72810` -> cave at `0x8F69580`, state in `.bss` at `0xE7C7F10`/`0xE7C7F14`) so cutscenes do not reset the filter strength between 100 ms ticks. If the site or cave is occupied, it falls back to override-slot updates only.
- Stands down automatically (clears the override slot and removes the hook) if Unlock hidden settings rows are detected, so LEE takes over.
- Supports both `CF_GAME` presets (game modifiers) and `CF_VARS` presets (using an empty host modifier and `.bss` buffer at `0xE7C7C00`). Only `CF_GAME` preset 1 (Vice Neon) has been tested on console.

## Configuration

The payload reads the first file it finds:

1. `/data/cfilter/colorfilter.txt`
2. `/data/leonida-ee/colorfilter.txt`
3. `/data/vi-patch/colorfilter.txt`

Format (both keys required, reloaded every second):

```ini
preset=1
strength=5
```

- `preset`: `0` = Off, `1..11` = preset index (out-of-range values become `0`).
- `strength`: `0` = preset default, `1..10` = 10% to 100%.

### Presets

| # | Name | Type | Default strength |
|---|---|---|---|
| 1 | Vice Neon | `CF_GAME` | 10 |
| 2 | Miami Pink | `CF_GAME` | 8 |
| 3 | Mexico Filter | `CF_VARS` | 10 |
| 4 | Golden Hour | `CF_GAME` | 10 |
| 5 | Synthwave | `CF_GAME` | 10 |
| 6 | Noir | `CF_GAME` | 10 |
| 7 | Old Film | `CF_GAME` | 10 |
| 8 | Night Vision | `CF_GAME` | 10 |
| 9 | Bleach | `CF_VARS` | 10 |
| 10 | Cold Blue | `CF_VARS` | 10 |
| 11 | Matrix | `CF_VARS` | 10 |

## Install

1. Copy `cfilter.elf` to `/data/pldmgr/payloads/local/cfilter/cfilter.elf`.
2. Add `local/cfilter` to `/data/pldmgr/autoload.txt` after `local/leonida-ee` (and after `kstuff`).
3. Reboot or load `cfilter.elf` manually. The payload stays resident and attaches each time GTA VI starts.

Logs are written to `/data/cfilter/payload.log` (previous session: `payload.log.1`).

## Build

Requires [ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk):

```sh
PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk make
```

Output: `cfilter.elf`.

`peek.c` is an optional manual read-only probe for checking the override slot and hook state on the console:

```sh
$PS5_PAYLOAD_SDK/bin/prospero-clang -O2 -o peek.elf peek.c
```

## Disable / uninstall

1. Set `preset=0` in `colorfilter.txt` and wait ~2 seconds so the payload clears the override slot and hook state. (Killing the payload while a filter is active leaves the last preset applied until the game restarts.)
2. Remove `local/cfilter` from `/data/pldmgr/autoload.txt` and stop `cfilter.elf`.

## Limitations

- Fixed addresses for GTA VI `PPSA38500` version `01.002.001` (base `0x400000`). Other game versions are unsupported.
- No in-game UI; configure via `colorfilter.txt`.
- Hook state must stay in `.bss`, not in the `.text` cave, because PS5 `.text` pages are execute-only (`SYSTEM_XO_VIOLATION`).
- `CF_VARS` presets (3, 9, 10, 11) have not been tested on console yet.
- The cave at `0x8F69580` overlaps the external range listed for some other payloads; if occupied, `cfilter` falls back to override-slot updates only.

Internal notes and console-specific history are in `FORK_NOTES.md`.
