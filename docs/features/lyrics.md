---
title: EspControl Lyrics
description:
  How to show time-synced lyrics on your EspControl panel while music is playing.
---

# Lyrics

EspControl can show time-synced lyrics on the [Media Cover Art](/features/media-cover-art) display while music is playing. The current line and the next line appear under the track details and advance in time with the song.

You will find the setting in **Settings > Sleep & Schedule > Media Cover Art > Show Lyrics** on the panel web page. It is off by default and requires **Show Cover Art** to be enabled.

## How It Works

When the track changes, the panel looks up the song on [LRCLIB](https://lrclib.net), a free community lyrics database, using the title, artist, album, and duration reported by Home Assistant. If time-synced lyrics exist for that song, they appear on the cover art display and follow the playback position, including after you seek or pause.

The panel is polite to the lyrics service: it makes one lookup per song, waits for rapid track skips to settle, and remembers when a song has no lyrics so it does not ask again.

## What To Expect

- **Works with any music source.** Lyrics are matched from the track details your Home Assistant media player reports, so Spotify, Music Assistant, Apple TV, Sonos, and others all work.
- **Coverage varies.** LRCLIB is community-sourced. Popular songs usually have synced lyrics; regional or brand-new releases may not. When no synced lyrics are found, the display simply shows the track details as normal.
- **Instrumental tracks** show a single "Instrumental" line.
- **Internet access required.** The lyrics lookup goes to `lrclib.net` over HTTPS, so the panel needs internet access, not just local network access.
- **Supported alphabets.** Lyrics render in the same character sets as track titles: Latin (including Central European), Cyrillic, Greek, and Hebrew. Languages such as Chinese, Japanese, Korean, Arabic, and Thai are not included in the panel fonts and will not display correctly.
- **Square displays.** On square panels where track details normally disappear after a few seconds, the details stay on screen while synced lyrics are available so the lyrics remain readable.
- **On the 4-inch 4848S040**, lyrics are memory-aware: the panel only starts a lyrics lookup when it has enough free working memory, so on a busy panel an occasional track may skip its lyrics. Lyrics on this panel also show fewer lines per song than the larger displays.

::: info Song not matching?
The lookup uses the exact title and artist your media player reports. If a song that should have lyrics is not matched, check what Home Assistant shows for `media_title` and `media_artist` on the media player entity - remixes, "feat." credits, and retitled versions sometimes differ from the database entry.
:::
