# FlipBox — CLAUDE.md

Flipper Zero FAP for reading/writing NFC tags used by the QIDI Box filament management system.

## Build

```zsh
# direnv activates venv and sets UFBT_HOME automatically
direnv allow

# build
direnv exec /home/kuno/d/flipbox ufbt

# output
dist/flipbox.fap
```

Without active direnv session:
```zsh
UFBT_HOME=/home/kuno/d/flipbox/.ufbt .venv/bin/ufbt
```

Switch SDK channel (stored in `$UFBT_HOME/current/ufbt_state.json`; ufbt has no env var for it):
```zsh
direnv exec /home/kuno/d/flipbox ufbt update --channel=rc   # or release / dev
```

## Dev environment

- **direnv** + **uv** — `.envrc` creates `.venv/`, installs `ufbt` via `uv pip install`
- **UFBT_HOME** = `.ufbt/` inside project root (not `~/.ufbt`)
- Target: f7. A FAP loads only on firmware with the **same API major** (`ApiTooOld`/`ApiTooNew` otherwise).
  As of 2026-10: OFW release 1.4.3 and Momentum mntm-012 are API 87; OFW 1.5.x-rc, Unleashed
  (since unlshd-090) and RogueMaster (since RM0713) are API 88. CI builds one pinned SDK per
  major and names the output `flipbox-api<major>.fap` (see Pitfalls).

## Project structure

```
flipbox.c / flipbox.h         — entry point, app struct, ViewDispatcher, SceneManager
qidi_tag.c / qidi_tag.h       — material/color tables, encode/decode helpers
nfc_worker.c / nfc_worker.h   — NFC read/write worker
spool_state.c / spool_state.h — spool state (block 8) parser
read_view.c / read_view.h     — read result view: bold-label rows, UP/DOWN scroll, buttons
scenes/
  scenes.h / scenes.c         — scene ID enum, three on_enter/on_event/on_exit arrays
  scene_menu.c                — main menu: Read Tag / Write Tag
  scene_read.c                — wait for tag, display result
  scene_write_cfg.c           — write config (VariableItemList: Printer/Material/Color/Maker/Write)
  scene_material_group.c      — material group picker (groups with materials on the selected printer)
  scene_material_select.c     — material picker filtered by group (Submenu)
  scene_color_select.c        — color picker (Submenu, 24 entries)
  scene_write.c               — write tag, display result
```

## NFC / QIDI tag format

- Chip: FM11RF08S (MIFARE Classic 1K compatible), 13.56 MHz, ISO 14443-A
- Data location: **Sector 1, Block 0** = absolute block **4**
- MIFARE Classic writes whole 16-byte blocks; keys and access bits are per sector (in its last
  block, the trailer). flipbox writes block 4 only and never block 8 or a trailer.
- Payload: 3 bytes, hex-encoded
  - `byte[0]` — Material Code (1–50)
  - `byte[1]` — Color Code (1–24)
  - `byte[2]` — Manufacturer Code (`[vendor_list]` in the cfg: 0 = Generic, 1 = QIDI)
  - `byte[3..15]` — reserved: zero on a fresh tag; writers keep them (read, modify, write)
- Write rule shared with the spool scale's tag writer (its tag format spec, block 4): read
  block 4 first, replace bytes 0–2, write the block back in one block write;
  if the read fails, write nothing. The scale tries only the FF key and writes only codes the
  Q2 table knows; flipbox tries both keys and writes from the selected printer's table.
- Auth keys tried in order:
  1. `D3:F7:D3:F7:D3:F7` — primary (from community implementations, not in official wiki)
  2. `FF:FF:FF:FF:FF:FF` — factory default
- Spec source: `RFID.md` (offline copy of https://wiki.qidi3d.com/en/QIDIBOX/RFID). The wiki's
  material table is stale; the source of truth for names is each printer's
  `config/officiall_filas_list.cfg` in QIDITECH/QIDI_Q2, QIDI_MAX4, QIDI_PLUS4 (see Materials).
- **Manufacturer byte (data[2]) is ignored by the box firmware.** Reverse-engineered from
  `box_rfid.py` (extracted from `.so`): after reading the tag, the box hardcodes `vendor = 1`
  regardless of what is written. The Maker field in the UI is cosmetic / future-proofing only.
- **No temperature data in the tag.** Print/drying temps are hardcoded in box firmware by
  material type, not stored on the chip. The wiki does not mention this.
- **Box firmware validation:** material `1–99` (wider than wiki's 1–50), color `1–24`.
  The Q2 V1.1.1 `box_rfid.so` (Cython) still carries the same constants (1, 24, 99) and symbol set
  as the Plus4 `box_rfid.py`; not decompiled. Community forks of the cfg add codes 51+ and vendors 2+.
- **QIDIStudio "gen-2 box"** (`identity: "box_v2"` in `multi_color_controller`) only hides the Unload
  button in Studio's UI; no different tag format was found.
- Firmware source: https://github.com/qidi-community/Plus4-Wiki/blob/main/content/qidibox-on-orcaslicer/original_source/box_rfid.py

## Spool state (block 8)

A spool scale (a separate, private project; this public repo does not name it) keeps the last
known spool state in **block 8** (sector 2): magic `0x42`, version, gross and tare weight in
grams, weighing and drying time (Unix, UTC), CRC-16/CCITT-FALSE. The scale's tag format spec
is the source of truth, with a reference tag (A0-73-2C-36) and its decoded values; follow its
version byte. flipbox reads version 1 only; a block failing the magic, the version or the CRC
means "no state", not an error.
flipbox does not write block 8. Read shows Net (only when both weights are known), Gross, Tare,
Weighed, Dried after Mfr, each only when known. Times are UTC, "10-16 19:00 UTC" for the
Flipper clock's year and the date alone for any other year: the Flipper has no time zone, its RTC
holds the local time it was synced to.

## NFC worker

`nfc_worker.c` uses `FuriThread` + synchronous `mf_classic_poller_sync_*` API.
Thread is started in `nfc_worker_start()` and runs for app lifetime.
Scene calls `nfc_worker_read()` / `nfc_worker_write()` → posts a request → thread picks it up →
calls `mf_classic_poller_sync_read_block` / `mf_classic_poller_sync_write_block` → fires user
callback → `view_dispatcher_send_custom_event`. A read first runs `iso14443_3a_poller_sync_read`
for the UID (`NfcWorkerResult.uid` → `app->last_uid`); without a tag it fails there, before any
login attempt. It then reads block 4 and block 8 (`NfcWorkerResult.spool` → `app->last_spool`);
block 8 failing to read only leaves the spool state invalid. A write reads block 4 first and
writes it back with the key that read it, bytes 0–2 replaced.

Auth keys tried in order: primary D3:F7:D3:F7:D3:F7, then factory default FF:FF:FF:FF:FF:FF.
Each sync call allocates a new poller and activates the tag again (`mf_classic_poller_sync.c`), so a
failed login doesn't need an explicit re-select before the next key.

**Why not event-based poller:** `mf_classic_poller_write_block` fails when called from
`MfClassicPollerEventTypeRequestMode` callback context. Read works but write silently fails.
Sync API (`mf_classic_poller_sync_write_block`) is the reliable path.

**Synchronization:** request (`cmd`), `write_data`, `generation` and `stop` live under one
`FuriMutex`. The worker takes the request atomically (resetting it to Idle) and remembers its
generation; every request, `nfc_worker_cancel()` and `nfc_worker_stop()` bump the generation, and
a result is delivered only if the generation is unchanged. So a cancelled or superseded request
never fires the callback, and the worker never writes `stop` (no lost shutdown).

**Cancellation:** Read and Write scenes call `nfc_worker_cancel()` in `on_exit`. A sync call that
is already on the air can't be aborted (it returns fast: without a tag the first activation
attempt errors out), but its result is dropped, the fallback-key attempt is skipped, and a write
cancelled while its block 4 read was on the air doesn't write.
`nfc_worker_stop()` sets `stop` and joins; the thread exits after the current sync call.

**Retry:** on fail the NFC scene posts the request again by calling `nfc_worker_read/write()`
again. Thread picks it up on the next loop iteration.

## Materials

Code → name mapping is **per printer**: each printer resolves codes through its own
`officiall_filas_list.cfg`, and the tables differ (Plus4 V1.7.1: 25 = PA12-CF, 27 unused; Q2/Max4:
25 = PA-CF, 27 = PA12-CF; Q2 lacks Max4's 15 = TPU-GF). Sources: QIDI_Q2 V1.1.1 (2026-01),
QIDI_MAX4 (2026-08), QIDI_PLUS4 V1.7.1 (2025-08).
**Plus5 / Q2C: no public cfg yet** — not offered in the printer list; README says so. Add them
once QIDI publishes `officiall_filas_list.cfg` for them.

`qidi_materials[]` has one row per (code, name) with a printer bitmask and a `QidiGroup`; sorted by
code except that PLA Basic and PLA Matte Basic lead, and menus keep that order. The first row on a
printer is its default material (`qidi_material_first_idx`), so PLA Basic on all three; lookups by
code are linear and don't depend on the order. Q2 = 42 rows, Max4 = 43, Plus4 = 32. Groups (`qidi_group_names[]`):
PLA, ABS, ASA, PA / Nylon, PET / PETG, Support, TPU / Flex, Other. The group picker hides groups
with no material on the selected printer.

The selected printer (`app->printer`) applies to both read and write, and is saved to
`/ext/apps_data/flipbox/settings.bin` (`saved_struct`) on exit as the raw `QidiPrinter` ordinal —
**append new printers at the end of the enum**, never insert or reorder. Invariant: `app->mat_idx` always
points at a row available on `app->printer`; switching printer keeps the row if shared, else
resets to the printer's first material.

## Navigation

- WriteCfg rows: Printer (left/right) / Material ... / Color ... / Maker (left/right) / Write Tag >.
  The row whose OK opened a scene is kept in scene state, so returning from a picker or from Write
  lands on it (writing several tags in a row is OK, BACK, next tag, OK). Entries from Menu and from
  Read → Edit & Write reset the state to 0 (Printer), so a fresh entry never starts one OK away
  from writing.
- Write flow: Menu → WriteCfg → MaterialGroup → MaterialSelect → (back to WriteCfg via
  `scene_manager_search_and_switch_to_previous_scene`) → ColorSelect → Write
- Read result (`read_view.c`) shows rows UID / Mat / Color / Mfr, then the spool state rows if
  the tag has one, with bold labels; four rows fit above the buttons and UP/DOWN scroll the rest
  (scrollbar on the right). The geometry copies the text box it replaced: baselines 10 + 12·n,
  label and value centered as one line, widths summed from glyph advances. Labels are short so
  the longest names ("Support For PET/PA", "Yellow-Green", a 7-byte UID, "Weighed: 10-16 19:00
  UTC" next to the scrollbar) fit one line each (checked on device). It offers "Edit & Write"
  only when material and color are both in the selected printer's table; editing would
  otherwise silently replace the unknown code.
- `scene_manager_search_and_switch_to_previous_scene(sm, FlipBoxSceneWriteCfg)` skips the
  group scene when returning from material select — user lands directly on WriteCfg.

## Device tests

Driven by the `rmrf-code:flipper` skill (`flipper.py info` / `flipper.py run -f ...`), which
takes screenshots and presses keys over USB RPC. Scenarios live in `tests/device/`:

- `smoke.steps` — menu, printer switching, per-printer groups/materials, row restore,
  persistence of the printer, read popup. No tag needed and never enters Write, so a tag left on
  the Flipper is safe. Run after every deploy.
- `nfc-roundtrip.steps` — **writes the tag twice** (PLA Silk / Red, then PA12-CF read back with
  Plus4 to check `#27` and the missing Edit & Write), and checks that a spool state in block 8
  survives the writes. Ask the user first; needs a spare MIFARE Classic 1K tag on the Flipper.
- `spool-read.steps` — reads the spool scale's reference tag and scrolls through its spool
  state rows; expects that tag's decoded values from the scale's spec. Read-only. The date
  expects hold only while the Flipper's RTC year is 2026.
- `screenshots.steps` — regenerates the six README screenshots (`NN-name.png`, copy into
  `screenshots/`). Writes PLA Silk / Red to the tag, so the same rule applies.

All scenarios stash `settings.bin` and restore it afterwards. Before deploying, `flipper.py info` gives the
device's API major; build with the matching SDK (see the CI matrix for the zip URLs).

## Pitfalls

- `SceneManagerHandlers` uses **three separate function pointer arrays** (`on_enter_handlers`,
  `on_event_handlers`, `on_exit_handlers`) — not a per-scene struct.
- Correct callback name: `variable_item_list_set_enter_callback` (not `set_selected_item_callback`)
- `view_dispatcher_enable_queue` is deprecated — do not use
- VariableItemList stores the **label as a pointer** (must outlive the item), while
  `variable_item_set_current_value_text` **copies** into a FuriString.
- VariableItemList column split is **fixed in pixels**: label x=6..73 (67px ≈11 chars), value
  centered at x=95 between 73..115 (42px ≈7 chars). Rendering of longer text differs by firmware:
  - Momentum (mntm-012, checked on device): label and value are clipped to their columns; the
    selected row marquee-scrolls both, unselected rows show the truncated start ("PLA Rapi").
  - OFW 1.4.3 / 1.5.1-rc (source only, not checked on device): plain `canvas_draw_str_aligned`,
    no clipping or scrolling, so a long value can spill past its column.
- Flipper display font is ASCII-only — no Unicode
- Inline `\e#bold\e#` / `\e*mono\e*` markup works only in `widget_add_text_box_element`, not in
  `widget_add_string_multiline_element`; text scroll takes `\e#` / `\e*` only at a line start,
  for the whole line. A text box drops lines that don't fit its height without any `...`, and
  wraps long lines, mid-word with the bold font. It can't scroll, hence the custom read view.
- `canvas_string_width` leaves out the last glyph's spacing; "Label:" measured with it runs into
  the value. Sum `canvas_glyph_width` to match the text box.
- In write_cfg: `...` suffix = opens submenu, `>` = executes action (space before `...`: `"%s ..."`)
- CI pins one SDK per API major (`matrix.include` in `.github/workflows/build.yml`, fetched with
  `ufbt update --hw-target=f7 --url=...`; URL mode requires `--hw-target`). Bump `sdk` there when
  a newer firmware of that major ships (e.g. 88 → OFW 1.5.x release), add a row for a new major.
- NFC worker uses FuriThread with STACK_SIZE=2KB; `stack_size=4KB` in `application.fam` is for the app main thread
