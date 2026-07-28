# lyrics_fetch — synced lyrics for the cover art screensaver

Fetches time-synced lyrics for the currently playing track and drives the
lyric lines shown on the [Media Cover Art](../../docs/features/media-cover-art.md)
screensaver. User-facing documentation lives in
[`docs/features/lyrics.md`](../../docs/features/lyrics.md); this file describes
how the feature works and how it is implemented.

## Functional overview

- While music plays, the cover art screensaver can show the **current** lyric
  line and a preview of the **next** line, advancing in time with the song
  (including after seek/pause).
- It is **opt-in**: the *Show Lyrics* toggle (`cover_art_lyrics_enabled`) lives
  in the screensaver settings on the device's own web page, is off by default,
  and requires *Show Cover Art* to be enabled.
- Lyrics come from [LRCLIB](https://lrclib.net), a free, key-less community
  lyrics database. Instrumental tracks show `Instrumental`; tracks without
  lyrics fall back to the normal cover art with no lyric lines.
- The lookup is polite: one request per song, rapid track skips are debounced
  into a single fetch, and "no lyrics" results are remembered so the same track
  is not requested again.
- LRCLIB's `/api/get` is an exact match on artist + title + album + duration.
  Spotify frequently reports a playlist/compilation album name (for example
  `Discover Meat Loaf`) that does not match the real album, so on a `404` the
  lookup retries once without the album filter. The duration match is kept, so
  the fallback still cannot pick a different-length version of the track.

## End-to-end flow

1. Home Assistant reports track metadata (`media_title`, `media_artist`,
   `media_album_name`, `media_duration`) for the cover art media player.
2. On a title/artist change, `cover_art_lyrics_track_changed`
   (`common/device/screen_cover_art.yaml`) calls `request_track(...)` on the
   `lyrics_fetcher` component.
3. The component debounces, then does a single HTTPS GET to LRCLIB, parses the
   JSON + LRC body into a size-capped line table, and fires `on_result`.
4. `on_result` runs `cover_art_lyrics_apply`, which shows/hides the lyric labels
   and handles the instrumental case.
5. A 250 ms interval runs `cover_art_lyrics_refresh`, which computes the current
   playback position, finds the active line with a binary search, and updates
   the two LVGL labels.

## Component internals (`components/lyrics_fetch/`)

`LyricsFetch` is an ESPHome external component
(`Parented<HttpRequestComponent>`, `AUTO_LOAD = ["json"]`,
`DEPENDENCIES = ["http_request"]`).

**Config options** (`__init__.py`):

| Option | Default | Purpose |
| --- | --- | --- |
| `http_request_id` | — | HTTP client used for the fetch |
| `url` | `https://lrclib.net/api/get` | Lyrics provider endpoint (allows a self-hosted LRCLIB) |
| `user_agent` | `EspControl` | User-Agent sent to the provider |
| `max_lines` | `250` | Cap on parsed lyric lines |
| `max_response_bytes` | `32768` | Cap on the downloaded body (devices set `65536`) |
| `debounce` | `1500ms` | Settle window before a fetch is issued |
| `min_internal_heap` | `20480` | Skip the fetch when free internal RAM is below this (TLS safety) |
| `on_result` | — | Automation fired with `bool found` when a lookup finishes |

**State machine** (`lyrics_fetch.cpp` / `.h`):
`IDLE → DEBOUNCE → READ → RETRY_WAIT → READY`/`EMPTY`. A single transient retry
(`MAX_RETRIES = 1`) is attempted after `RETRY_DELAY_MS = 10 s` on network/5xx
failures; a stalled read aborts after `READ_STALL_TIMEOUT_MS = 10 s`.

**Memory-aware storage.** All bulk data lives in PSRAM-preferred allocations
(`RAMAllocator`): the download buffer, a lyric **text arena** (`char*`,
`MAX_TOTAL_TEXT_BYTES = 16384`), and a compact **entry table** of
`{ time_ms, text_offset }` records. This keeps scarce internal RAM free on
low-heap devices. The `min_internal_heap` gate (with up to `MAX_HEAP_WAITS = 3`
retries `HEAP_WAIT_DELAY_MS = 5 s` apart) defers a fetch when internal RAM is
momentarily too tight to open a TLS connection safely.

**LRC parsing.** The JSON response (`syncedLyrics`, `plainLyrics`,
`instrumental`) is parsed with `json::parse_json`; the LRC text parser skips
`[key:value]` metadata tags, supports multiple `[mm:ss.xx]` timestamps per line,
and stops at `max_lines` / `MAX_TOTAL_TEXT_BYTES`.

**Public API** used by the firmware:

- `request_track(artist, title, album, duration_s) -> bool` — debounced; returns
  `true` when the lyric state changed. A repeat call for the current track only
  refreshes late-arriving album/duration without a second fetch.
- `has_synced()` / `is_instrumental()` / `ready()` / `line_count()`.
- `line_index_for(position_s) -> int` — binary search for the active line
  (`-1` before the first line).
- `line_text(index) -> const char*` — valid until the next track change.
- `clear()` — drop all data and cancel any in-flight request.

## Cover art integration (`common/device/screen_cover_art.yaml`)

- **Component instance** `lyrics_fetcher` with `on_result: cover_art_lyrics_apply`.
- **Widgets**: `cover_art_lyrics_current_label` and `cover_art_lyrics_next_label`
  inside `cover_art_track_panel`.
- **Scripts**: `cover_art_lyrics_track_changed` (issues the lookup),
  `cover_art_lyrics_apply` (show/hide + instrumental), `cover_art_lyrics_refresh`
  (per-tick line selection), `cover_art_lyrics_clear` (reset on track change).
- **Refresh cadence**: a 250 ms `interval` calls `cover_art_lyrics_refresh` only
  while the screensaver is active, media is playing, lyrics are enabled and
  synced lyrics exist — a cheap no-op otherwise.
- **Playback position**: the panel subscribes to `media_position`,
  `media_duration` and `media_position_updated_at` and anchors the position
  against Home Assistant's wall-clock timestamp; `cover_art_lyrics_refresh`
  interpolates between ticks with `millis()` so lines land close to their
  timestamps.
- **Title fit**: when synced lyrics are showing and a long title would wrap to
  three or more lines, `cover_art_sync_track_text` switches the title to a
  smaller per-device font (`cover_art_title_font_small`) so the lyrics keep
  their vertical space.

## Per-device tuning

The lyric caps are set per device in `devices/<slug>/packages.yaml` (generated by
`scripts/generate_device_slots.py`). Because every bulk buffer is PSRAM-backed, the
size caps are generous on all panels; only the debounce differs, keeping the
low-heap S3 (`ESPCONTROL_LOW_HEAP_COVER_ART`) less chatty during rapid skips:

| Device | `max_lines` | `max_response_bytes` | `debounce` |
| --- | --- | --- | --- |
| guition-esp32-s3-4848s040 (low-heap) | 250 | 65536 | 3000 ms |
| esp32-p4-* panels | 250 | 65536 | 1500 ms |

A dense track (for example a wordy rap song) can return a JSON body well over 20 kB
because LRCLIB includes both the plain and synced lyrics; the earlier 16 kB cap
rejected those outright even though the buffer never touches internal RAM.

## Notes & constraints

- Only LRCLIB's `/api/get` shape is supported (fields: `trackName`, `artistName`,
  `albumName`, `duration`, `instrumental`, `plainLyrics`, `syncedLyrics`). The
  provider does not return a release year, cover art, or other metadata.
- The setting entity `cover_art_lyrics_enabled` is `internal: true` — it is
  controlled from the device web page, not exposed to Home Assistant.
- On the low-heap S3 the fetch competes with the display/WiFi for internal RAM;
  the PSRAM arenas and the `min_internal_heap` gate exist to keep it safe.
