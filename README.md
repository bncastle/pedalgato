# pedalgato

A tiny Windows tray daemon for the **Elgato Stream Deck Pedal** (`VID 0x0FD9`,
`PID 0x0086`), written in plain C17 with the Win32 API. It is a Windows take on
[`markjaquith/laminar-terrace`](https://github.com/markjaquith/laminar-terrace):
press the pedal and pedal combinations are typed into whatever app is in front
of you, with different bindings per application.

- One thread, one wait loop, about 1 MB of working set.
- Direct HID access through `hid.dll` / SetupAPI (no Stream Deck software).
- Keystrokes synthesized with `SendInput`; modifiers are reference-counted and
  never left stuck.
- INI configuration with per-app overrides (exact names or `*`/`?` wildcard
  patterns), watched with `ReadDirectoryChangesW` and hot-reloaded. If no
  config file exists when pedalgato starts, it writes a starter config there.
- Tray icon with **Reload Config**, **Pause/Resume** and **Exit**. A red icon
  and a notification report config mistakes while the last good config keeps
  working.
- No installer, no runtime dependencies beyond Windows 10/11 x64 (static CRT).

## Building

Requires Visual Studio 2022+ (or Build Tools) with the C++ workload and a
Windows 10/11 SDK. From a normal terminal in this folder:

```bat
build.cmd            :: build the daemon and run the unit tests
build.cmd build      :: build build\pedalgato.exe only
build.cmd test       :: build and run the core unit tests only
build.cmd run        :: build and launch the daemon
build.cmd clean      :: remove build\
```

`build.cmd` locates `vcvars64.bat` with `vswhere.exe`; set the `VCVARS64`
environment variable to a full path to override that. You can also build from
an already-initialized "x64 Native Tools Command Prompt" by running the `cl`,
`rc` and `link` steps from `build.cmd` directly.

## Running

Double-click `build\pedalgato.exe`, or launch it with options:

```
pedalgato.exe [options]

  -c, --config <path>   Config file (default: %APPDATA%\pedalgato\config.ini)
      --log <path>      Log file (default: %LOCALAPPDATA%\pedalgato\pedalgato.log)
      --no-log          Disable file logging
  -h, --help            Show help
      --version         Show version
```

`PEDALGATO_CONFIG` and `PEDALGATO_LOG` environment variables work as
alternatives to the matching options.

**First run:** if the config file does not exist when pedalgato starts, it
creates the folder if needed and writes a starter config there (from a
built-in copy of [`config.example.ini`](config.example.ini)), then loads it.
An existing file is never overwritten. The starter's example bindings are
commented out, so the pedals stay quiet until you uncomment and edit them.

A toast card then appears just above the notification area saying the starter
config was created and showing its path:

- **Open folder** opens Explorer with the new `config.ini` selected (or just
  its folder if the file has since moved), then closes the toast.
- **Dismiss** (or `Esc`, or clicking the card's close) closes it; it also
  fades away on its own after about 15 seconds unless the pointer is resting
  on it (45 seconds at most). It never steals focus from the current app.

Unpackaged Win32 apps cannot add custom buttons to Windows' own toast
notifications, so this notice is a small topmost popup styled like a toast.
If the file cannot be created (for example the folder is read-only), no toast
is shown; pedalgato logs a warning and keeps running with all pedals disabled.

Only one instance runs per user session; launching a second copy shows a short
notice. The process exits only via the tray menu's **Exit** (or a normal
Windows shutdown), and it removes its tray icon and releases any held keys on
the way out.

To start it at login, put a shortcut to `pedalgato.exe` in `shell:startup`
(`Win+R`, then `shell:startup`).

### Tray icon

| State            | Icon                                | Tooltip                    |
| ---------------- | ----------------------------------- | -------------------------- |
| Running          | blue badge with three pedal bars    | `pedalgato - running`      |
| Paused           | grey badge with pause bars          | `pedalgato - paused`       |
| Config error     | red badge with exclamation mark     | `pedalgato - config error` |
| No config file   | blue badge                          | `pedalgato - no config file` |

Right-click for **Reload Config**, **Pause**/**Resume**, **Exit**. Clicking a
config-error notification opens the full error text. If Explorer restarts, the
icon re-registers itself.

## Configuration

The file is INI-style. This is what an active configuration looks like:

```ini
[config]
debug_level = info

[default]
hold_threshold_ms = 250
left.tap = ctrl+shift+m
center.hold = ctrl+alt+shift+space
right.press = ctrl+shift+v

[app:code.exe]
hold_threshold_ms = 300
left.tap = ctrl+shift+p
right.hold = alt+shift+up

[app:slack.exe]
left.tap = ctrl+shift+space
center.hold = ctrl+alt+space
right = none
```

[`config.example.ini`](config.example.ini) is the complete commented starter
template that gets written on first run; its example bindings are commented
out and ready to uncomment. The block above shows the same kind of bindings
enabled.

### Sections

- `[config]` — daemon-wide settings such as `debug_level`. Optional; at most
  one, and allowed in any position. An empty `[config]` is valid.
- `[default]` — base bindings used when no `[app:...]` section applies (or
  when the matching app sections do not mention a pedal). Optional; at most
  one.
- `[app:<exe or pattern>]` — overrides for a foreground program. The name is
  normalized to its lowercase basename with an `.exe` suffix and may contain
  the wildcards `*` and `?` (see [App name patterns](#app-name-patterns)):
  `[app:Slack.exe]`, `[app:C:\Program Files\Code.exe]`, `[app:code]`,
  `[app:godot*.exe]` and `[app:tool?.exe]` all work, and duplicates after
  normalization are rejected. Up to 64 app sections. The foreground program is
  matched by executable basename, not window title.

Names and keys are case-insensitive. Comments start with `;` or `#` at the
start of a line, or after whitespace inside a value (`left.tap = ctrl+a ; tap`).
Wrap a value in double quotes to include leading/trailing spaces or treat `;`
and `#` literally. UTF-8 with or without a BOM is accepted. Limits: 256 KiB
file, 2047 characters per line.

### Logging

Log verbosity is set in the `[config]` section:

```ini
[config]
debug_level = info      ; debug, info (default), warning, or error
```

Values are case-insensitive; `warn` is accepted as an alias for `warning`.
`debug_level` is only allowed in `[config]`, and `[config]` only accepts
`debug_level`. Omitting the section or the key leaves the default `info`; an
empty `[config]` is valid. The setting is checked when the file loads and on
hot reload:

| Setting   | Messages written to the log                                      |
| --------- | ---------------------------------------------------------------- |
| `debug`   | debug, info, warning, error                                      |
| `info`    | info, warning, error (default)                                   |
| `warning` | warning, error                                                   |
| `error`   | error only                                                       |

Each setting includes its own severity and all more severe ones (listed lower
in the table):

- **error** — something failed: a config parse error or failed reload, a
  HID/SendInput failure, a fatal startup or out-of-memory failure.
- **warning** — running degraded, retrying, or cleaned up after something
  odd: a config file that could not be written or is missing, a failed hook or
  device notification, watch/HID recovery, a failed tray icon add, or
  modifiers force-released by the safety net.
- **info** — normal lifecycle and operation: startup, config loads and manual
  reloads, `ready`, watch established, pedal edges and emitted combos, HID
  connect/disconnect, pause/resume, tray re-add and shutdown.
- **debug** — detailed internals: foreground changes (`foreground: ...`),
  reload scheduling, unrelated directory events in the config folder and
  per-report pedal state.

Filtering happens before formatting or writing, so quieter settings cost
almost nothing. Lines emitted before the first config load use the default
`info`. On a successful load or reload the new level applies atomically with
the new config; if the level changed, one confirmation line `log level set to
<name>` is always written at a severity the new level allows. An invalid
reload keeps both the previous config and its level, and its error is always
logged. Deleting the config file returns the level to `info`. `--no-log` and
the 512 KiB log rotation are unaffected.

### App name patterns

`[app:...]` accepts shell-style glob patterns over the executable's file name:

| Syntax | Matches                                      |
| ------ | -------------------------------------------- |
| `*`    | any run of characters, including none        |
| `?`    | exactly one character                        |

- Matching is against the whole basename and is case-insensitive:
  `[app:godot*.exe]` matches `godot_v4.8-stable_win64.exe` and
  `godot_v4.9-beta1_win64.exe`, but not `mygodot.exe`; use `[app:*godot*.exe]`
  to match anywhere in the name.
- There is no regex or character-class syntax, and no escaping: Windows file
  names cannot contain `*` or `?`, so every one of them in a section header is
  a wildcard. `[a-z]` has no special meaning and simply matches those literal
  characters.
- Normalization happens before matching: directory components are dropped, the
  name is ASCII-lowercased, an `.exe` suffix is added when missing (so
  `[app:godot*]` means `[app:godot*.exe]`), and runs of `*` collapse
  (`[app:godot**.exe]` is the same section as `[app:godot*.exe]`).
- `[app:*]` (normalized to `[app:*.exe]`) is allowed and matches every
  program. It is just the broadest app layer; `[default]` is usually clearer.
- Matching is byte-wise with ASCII case folding, like the rest of the config.
  Exact non-ASCII names work as before; avoid `?` with non-ASCII names because
  it matches one byte, not one character.

**When several sections match.** Each pedal is resolved independently. Among
the matching app sections that mention that pedal, the most specific pattern
wins:

1. more literal (non-wildcard) characters;
2. then fewer wildcards, so an exact `[app:godot.exe]` beats `[app:godot*.exe]`
   when `*` would match nothing;
3. then the section that appears earlier in the file.

If no matching section mentions a pedal, it falls through to broader matching
sections and finally to `[default]`:

```ini
[default]
right.tap = ctrl+z

[app:godot*.exe]
left.tap = ctrl+shift+g
center.hold = space

[app:godot_v4.9*.exe]
left = none              ; disables left for 4.9 only
```

In `godot_v4.9-beta1_win64.exe`, `left` is disabled (the more specific
`none`), `center` holds `space` (from the broader `godot*.exe`), and `right`
taps `ctrl+z` (from `[default]`). In `godot_v4.8-stable_win64.exe`, `left`
taps `ctrl+shift+g`, `center` holds `space`, and `right` taps `ctrl+z`.

A `<pedal> = none` in the winning section counts as mentioning the pedal and
blocks fallback to broader patterns and `[default]`. A winning gesture brings
the threshold computed in its own section; a section that only sets
`hold_threshold_ms` does not change a binding inherited from another section.

### Bindings

Inside a section, each of the three pedals (`left`, `center`, `right`) accepts:

| Key                      | Meaning                                                                 |
| ------------------------ | ----------------------------------------------------------------------- |
| `<pedal>.press = <combo>`| Fire `<combo>` once the moment the pedal goes down.                     |
| `<pedal>.tap = <combo>`  | Fire once on release, if the press was not long enough to be a hold.    |
| `<pedal>.hold = <combo>` | Hold `<combo>` down while the pedal is down (or once the threshold passes, if combined with `press`/`tap`). |
| `<pedal> = none`         | Disable this pedal for this section (overrides `[default]`).            |

`press`, `tap` and `hold` may be combined:

| Combination            | Behavior                                                              |
| ---------------------- | --------------------------------------------------------------------- |
| `press` only           | Fires on pedal down.                                                  |
| `tap` only             | Fires on pedal release.                                               |
| `hold` only            | Combo goes down immediately and stays down until release.             |
| `hold` + `tap`         | Release before the threshold: `tap`. Hold past the threshold: `hold` starts and stops at release. |
| `hold` + `press`       | Release before the threshold: `press` combo acts as the tap. Past the threshold: `hold`. |
| `hold` + `press` + `tap` | `press` fires immediately on down; `tap` fires on an early release; `hold` starts at the threshold and stops at release. |
| `press` + `tap` (no hold) | `press` fires on down, `tap` fires on release.                      |

If the pedal is released after the threshold but before the next timer tick,
it still counts as a hold: the hold keys are pressed and released together.

Setting a gesture to `none` leaves it unset while still marking the pedal as
mentioned in that section.

**Per-pedal replacement.** Within a section, mentioning a pedal in any way —
any gesture, even `none`, or `<pedal> = none` — replaces less specific
sections completely for that pedal. Pedals not mentioned in a matching
`[app:...]` section fall through to broader matching app sections and then to
`[default]`. There is no per-gesture merging.

**Thresholds.** `hold_threshold_ms` defaults to 250 ms and accepts 0 through
3,600,000. Resolution order for a pedal:

1. `<pedal>.hold_threshold_ms` in the same section (only allowed when that
   section mentions the pedal);
2. `hold_threshold_ms` in the same section;
3. `hold_threshold_ms` in `[default]` (applies to app sections too);
4. 250 ms.

### Key combos

A combo is zero or more modifiers plus at most one other key, joined with `+`:

- Modifiers: `ctrl` (`control`, `ctl`), `alt` (`opt`, `option`), `shift`,
  `win` (`windows`, `cmd`, `command`, `super`, `meta`). A combo may be
  modifier-only (e.g. `ctrl+shift`). Each modifier is sent as its left-hand
  key, and modifier order is normalized to `ctrl+alt+shift+win` when logging.
- Letters `a`–`z` and digits `0`–`9` (not keypad).
- Punctuation: `equal`/`=`, `minus`/`-`, `left_bracket`/`[`, `right_bracket`/`]`,
  `quote`/`'`, `semicolon`/`;`, `backslash`/`\`, `comma`/`,`, `slash`/`/`,
  `period`/`.`, `grave`/`backtick`/`` ` ``.
- Editing/navigation: `return`/`enter`, `tab`, `space`, `backspace`,
  `delete`/`del`/`forward_delete`, `insert`/`ins`, `escape`/`esc`,
  `home`, `end`, `page_up`/`pageup`, `page_down`/`pagedown`, `left`/`left_arrow`,
  `right`/`right_arrow`, `up`/`up_arrow`, `down`/`down_arrow`.
- Function keys `f1`–`f24`.
- `fn` and `globe` are rejected: they are macOS-only keys.

Combos are sent as virtual keys, so the active keyboard layout decides which
character a punctuation key actually types (e.g. `ctrl+shift+3`).

### Errors and hot reload

The daemon watches the config file's directory and reloads about 200 ms after
the last change, ignoring unrelated files in the same directory. Before a new
file is swapped in, all active holds are released, pending gestures are
dropped, held modifiers are force-released, and the foreground program is
re-resolved (on success and on failure alike).

- A valid file atomically replaces the active config; every later pedal press
  uses the new bindings.
- An invalid file keeps the previous valid config active. The tray icon turns
  red, its tooltip shows the error, and a notification appears. Saving a valid
  file clears the error and restores the normal icon.
- Deleting the file while pedalgato runs means "valid empty config": all
  pedals are disabled and the tooltip says `no config file`. The file is not
  recreated until the next start, and re-creating it yourself reloads it right
  away. Restarting pedalgato writes a fresh starter config.
- Errors are reported as `line N: ...` where possible, e.g.
  `config.ini: line 4: invalid key combo "ctrl+notakey": unknown key "notakey"`.
- **Reload Config** in the tray menu forces an immediate reload regardless.

Every save is parsed into a fresh staging config; the old config is only freed
after the new one has been accepted.

### Focus changes, held keys and pause

The foreground executable is tracked with `SetWinEventHook(EVENT_SYSTEM_FOREGROUND)`
(a cheap lookup when a pedal is actually pressed guards against races). When
focus moves to a different window, any active hold and configured tap timers
are cleared and all held modifiers are force-released before the new
foreground program is resolved, so a hold can never leak into the next
application. If a pedal is still physically down at that moment, it does not
re-fire until it is released and pressed again.

While paused, pedal input is ignored, everything held is released, and the
icon turns grey. Resuming re-resolves the foreground program.

Combos held by an active `hold` are released on: pedal release, focus change,
config reload, pause, pedal disconnect/reconnect, and exit. As a last line of
defense, the injector tracks a reference count for every modifier it pressed
and force-releases any that remain.

### Notes for laptop/compact keyboards and remapping users

Input is injected at the virtual-key level with `SendInput`. Bind combos the
focused app actually listens for. A combo involving the Windows key or
Alt+Tab may be handled by the shell before the foreground app sees it.

## Files and logs

- Config: `%APPDATA%\pedalgato\config.ini` (or `--config`). The directory is
  created at startup if missing, and a starter config (CRLF line endings) is
  written if the file does not exist yet.
- Log: `%LOCALAPPDATA%\pedalgato\pedalgato.log` (or `--log` / `--no-log`),
  rotated to `pedalgato.log.old` once it passes 512 KiB. Config loads, reloads
  and errors, pedal edges, emitted combos, HID attach/detach, pause/resume and
  exit are logged with local timestamps. What gets written is controlled by
  [`debug_level`](#logging) in `[config]`; foreground changes are debug-level.

Troubleshooting:

- **Need more detail in the log**: set `debug_level = debug` in `[config]`,
  save the config, reproduce the problem, then check the log. Remember that
  `warning` or `error` suppress info-level lines.
- **"Pedal not found"**: the daemon retries every second and whenever a USB
  HID device arrives. Make sure the pedal is plugged in and that no other
  program (Stream Deck software, another copy of pedalgato, a VM) has claimed
  it. Plugging it in or re-plugging it while pedalgato runs is picked up
  through `WM_DEVICECHANGE`.
- **Nothing happens in an elevated app**: Windows blocks `SendInput` from a
  normal-integrity process to elevated windows (UIPI). Run pedalgato at the
  same integrity level if you need that.
- **Config error notification**: click it, or check the log, to see the line
  number and reason.

## Project layout

```
src/keys.c, keys.h        key combo parsing/formatting and virtual-key table
src/config.c, config.h    INI parser, model, resolution, validation
src/loglevel.h            log severity levels shared by config and logger
src/engine.c, engine.h    pure press/tap/hold state machine
src/report.c, report.h    Stream Deck Pedal input-report parser
src/inject.c, inject.h    SendInput synthesis and modifier refcounts
src/frontmost.c, .h       foreground executable lookup
src/hid.c, hid.h          SetupAPI enumeration + overlapped HID reads
src/watch.c, watch.h      ReadDirectoryChangesW watching and recovery
src/util.c, util.h        time, strings, path helpers, file logging
src/main.c                tray, hidden window, hot reload, event loop
src/toast.c, toast.h      first-run "starter config created" toast card
src/default_config.ini    starter config embedded in the exe (RCDATA);
                          build.cmd checks it matches config.example.ini
src/pedalgato.rc          icons, manifest, version resource, starter resource
src/icons/*.ico           generated tray/application icons
config.example.ini        copy of the starter config, also kept in the repo root
tests/test_main.c         unit tests for keys, config, engine, report and log levels
tools/make_icons.py       regenerates src/icons/*.ico (standard library only)
```
