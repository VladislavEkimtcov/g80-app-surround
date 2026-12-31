# Surround

5.1 albums from the SD card or a USB stick on the Genesis G80's own surround system: menu, the new albums, Cover Flow, albums, artists,
songs, Now Playing. The music goes on behind other apps (CarPlay): the player is the app's service.

Free, MIT. Not connected with Genesis, Hyundai, Harman, Dolby, DTS or Apple.

**On a car** (2017 G80, 17-speaker Lexicon, December 2026): AC-3 and DTS from files play in 5.1, with CarPlay running beside them. The changes since
0.4.0 (Minimize, giving way when you ask for SiriusXM by voice, going on after a start at which the car has no source of its own, BACK from the car's Sound
screen, the bubbles in the middle, the new voice of the sound check) are tested in the emulator, not yet
in a car. Before a format plays for the first time, the sound check has each speaker say its name, at low volume, and keeps what you answer. If the
amplifier does not decode a format, the car mixes it down to stereo.

## Install

With the [G80 Apps installer](https://github.com/VladislavEkimtcov/g80-installer): tick Surround, put your `Surround` folder on the same SD card or
USB stick, plug it into the car. It needs the Apps launcher 1.11.0 or later, which the installer puts there, too. No music comes with the app.

## In the app

- **Resume Playback** (on by default): when the car starts, the music goes on where it was, unless you had stopped it or chosen another source.
- **Side menu** (MENU, or the three lines at the top right): Minimize, the car's own Sound Settings, shuffle, repeat, Resume Playback, sound check.
- **SEEK**, on the wheel or the panel, is the next or previous song whatever is on the screen, also behind CarPlay or the car's own map (launcher 1.13.0
  or later; with an older one the button stays the car's). While the car's own source plays, SEEK is the car's.
- **Moving within a song:** in Now Playing, turn the dial left past "previous" onto the time bar and push. Now turning moves the position: 5 seconds a
  click, more when you spin it fast. Push is play or pause, BACK ends it. If the music plays, it goes on from the new place; if it is paused, it stays
  paused. It stops 3 seconds before the end, so turning never skips to the next song. A touch on the bar works, too.
- **New** (main menu): the albums you put on the card last, newest first, 20 at most. An album leaves the list when 20 newer ones are there, or when the
  newest is more than 60 days younger; playing it, however often, changes nothing. What counts is when its folder was made on the card.
- **Suggestions** (main menu, and **More Like This** in the side menu): picks albums and builds a smooth **Play Mix** from genre and vibe tags using
  IDF-weighted soft tag similarity, era proximity, two-hop neighbor smoothing, and artist diversity. Includes 8 **Moods** (*Late Night Drive*, *Road Trip*,
  *5.1 Showcase*, *Deep Groove*, *Heavy & Dark*, *Chill & Warm*, *Space & Trippy*, *Epic & Dramatic*). Works with legacy `genre`-only albums too.
- **Minimize** goes back to Apps from any screen while the music plays on; Surround then opens again where you left it.
- **Queue:** touch **+** beside a song (in an album, Songs or Search) or **Add Album** under a cover; with the dial, tilt right on a song, or MENU, "Add to
  Queue" for whatever is selected. Queued songs play after the current one, then the album goes on. The tick takes a song out again. The button in the
  title bar shows how many wait and opens the queue from any screen: pick a song, then Play Now, Move to Top, Up, Down or Remove. The queue stays when you
  start another album, shuffle, or switch the car off; a song leaves it when it has played. Up to 100 songs.
- **Search:** touch the keys, or turn the dial through them and push.

## Music

`Surround/<Artist> - <Album>/` at the top of the card:

| File | |
|---|---|
| `NN Title.ac3` / `.dts` | 48 kHz, constant bit rate (DTS: 512 samples a frame, up to 1509 kbit/s) |
| `album.json` | `{"artist", "album", "year", "genre", "genres": [...], "vibes": [...], "tracks": [{"title", "file", "secs"}]}`; without it the file names are used |
| `tags.json` *(in `Surround/`)* | optional sidecar `{"albums": {"Artist - Album": {"genres": [...], "vibes": [...]}}}` filling missing tags without rewriting `album.json` |
| `cover.jpg`, `thumb.jpg` | 400 x 400 and 80 x 80, baseline JPEG |
| `flow.bin` | the cover turned for Cover Flow, made on the computer (`tools/flow_card.py CARD` for a card that lacks them). Without it the app makes the pictures itself, slowly |

`tools/surround_pack.py` makes such folders from unprotected DVD-Video images of music discs you own (it does not remove copy protection). An hour is about 200 MB at 448 kbit/s.
`tools/surround_tags.py` validates genre/vibe tag catalogs, applies them to `Surround/` (`--mode sidecar`, `album`, or `both`), and previews matches.

## How it works

`surround.c` (screen) talks over a Unix socket to `surroundd.py` (service), which wraps the frames as IEC 61937 bursts for
`aplay` on the S/PDIF output and takes the car's audio source 0x61 the way the CarPlay app does (`vendor/`, copied from
`g80-app-carplay`). The driver's choice of another source always wins; while the car speaks, the music waits.
The player asks the launcher before it takes the sound, waits while another app speaks, and lets go when the driver plays
something in another app (`docs/SHARING_THE_CAR_DESIGN.md`). CarPlay asks, too, from 1.8.0 on; with an older one keep its
"Enable audio relay" off, it uses the same output. `sr_keep.py` keeps the list and the place on the card
(with your queue; every 10 s, two records in turn, so a power cut loses nothing) and `sound_log.txt`: who had the sound when, and why it changed; `sr_car.py` opens the car's Sound screen and asks whether the car is on.

## Build, test, release

Clone it beside `g80-platform`; macOS with `brew install llvm lld ffmpeg`. `./test.sh` tests on the Mac, `./package.sh` builds
`dist/surround-<VERSION>.g80pkg`, `tests/emulator_*.sh` run in the platform's emulator with your own firmware dump. A tag `v<VERSION>` makes the
release; then `tools/g80source.py add <asset URL>` in `g80-source`.

## Licence

MIT. The voice of the sound check is made with [Piper](https://github.com/OHF-Voice/piper1-gpl) and the `ljspeech` voice from
[piper-voices](https://huggingface.co/rhasspy/piper-voices) (MIT), trained on the [LJ Speech](https://keithito.com/LJ-Speech-Dataset/) recordings
(public domain); `tools/make_sounds.sh` makes the files again.
