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
- **Side menu** (MENU, or the three lines at the top right): Minimize, the car's own Sound Settings, Add to Queue, More Like This, Store in Jukebox,
  shuffle, repeat, Stop Music; Autoplay, Resume Playback and the sound check while there is room, and always in Settings.
- **SEEK**, on the wheel or the panel, is the next or previous song whatever is on the screen, also behind CarPlay or the car's own map (launcher 1.13.0
  or later; with an older one the button stays the car's). While the car's own source plays, SEEK is the car's.
- **Moving within a song:** in Now Playing, turn the dial left past "previous" onto the time bar and push. Now turning moves the position: 5 seconds a
  click, more when you spin it fast. Push is play or pause, BACK ends it. If the music plays, it goes on from the new place; if it is paused, it stays
  paused. It stops 3 seconds before the end, so turning never skips to the next song. A touch on the bar works, too.
- **New** (main menu): the albums you put on the card last, newest first, 20 at most. An album leaves the list when 20 newer ones are there, or when the
  newest is more than 60 days younger; playing it, however often, changes nothing. What counts is when its folder was made on the card.
- **Autoplay** (on by default): when an album is over, songs like it play on, also while another app is on the screen. The driver's queue comes first.
  Now Playing says "Autoplay", and below the buttons what comes next. Nothing on the card is like the album: the music ends as before.
- **More Like This** (side menu, for what is selected or playing; also a button on each album): **Play Similar Songs** makes a mix of about 60 songs. If
  the song is playing it plays on and the mix comes behind it; your queue stays. The page also leads to similar albums, more of the same genre, mood, years
  or artist, and has **Never Suggest This Album**.
- **Suggestions** (main menu): **For You** is made from what you really listened to, what you heard last counting most; a suggested song that you skip
  within 45 seconds counts against its album, and what you just heard waits a while. **Moods** has eight more: *Late Night Drive*, *Road Trip*,
  *5.1 Showcase*, *Deep Groove*, *Heavy & Dark*, *Chill & Warm*, *Space & Trippy*, *Epic & Dramatic*. **Play Mix** plays songs of the shown albums: no
  intros and interludes, not the same artist or album close together. All of it is worked out in the car, from the tags on the card; nothing is sent
  anywhere.
- **Store in Jukebox** (side menu, for the selected album): copies it to the car's internal disk, so it also plays when a smaller card, or one without
  it, is in the slot. Surround itself must be on that card. The copy runs behind the music, one album at a time, slower while music plays; close the
  screen if you like. **Remove from Jukebox** takes it out again and asks twice if the album is not on this card. Settings, **Jukebox** lists what is
  there and the room left; 2 GB always stay free. The car's own *Format Jukebox* and *Factory Reset* delete these albums, too. (New in 0.12.0; tested in
  the emulator, not yet in a car.)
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
| `tags.json` *(in `Surround/`)* | optional sidecar `{"albums": {"Artist - Album": {"genres": [...], "vibes": [...]}}}` filling missing tags without rewriting `album.json`. Names are compared by letters and digits only, so `AC/DC` finds the folder `AC-DC`. Without tags there are only years and artists to go by |
| `cover.jpg`, `thumb.jpg` | 400 x 400 and 80 x 80, baseline JPEG |
| `flow.bin` | the cover turned for Cover Flow, made on the computer (`tools/flow_card.py CARD` for a card that lacks them). Without it the app makes the pictures itself, slowly |

`tools/surround_pack.py` makes such folders from unprotected DVD-Video images of music discs you own (it does not remove copy protection). An hour is about 200 MB at 448 kbit/s.
`tools/surround_tags.py` validates genre/vibe tag catalogs, applies them to `Surround/` (`--mode sidecar`, `album`, or `both`), and previews matches:
`python3 tools/surround_tags.py apply CATALOG.json CARD/Surround --mode sidecar`.

## How it works

`surround.c` (screen) talks over a Unix socket to `surroundd.py` (service), which wraps the frames as IEC 61937 bursts for
`aplay` on the S/PDIF output and takes the car's audio source 0x61 the way the CarPlay app does (`vendor/`, copied from
`g80-app-carplay`). The driver's choice of another source always wins; while the car speaks, the music waits.
The player asks the launcher before it takes the sound, waits while another app speaks, and lets go when the driver plays
something in another app (`docs/SHARING_THE_CAR_DESIGN.md`). CarPlay asks, too, from 1.8.0 on; with an older one keep its
"Enable audio relay" off, it uses the same output. `sr_suggest.c` compares the
albums: tags weighted by how rare they are, related genres and moods, years, the neighbours' neighbours. The screen sends such songs to the player with each
album, so the player needs nobody when the album is over. `sr_keep.py` keeps the list and the place on the card
(with your queue; every 10 s, two records in turn, so a power cut loses nothing) and `sound_log.txt`: who had the sound when, and why it changed; `taste.0` and `taste.1`: what was listened to, for For You; `sr_store.py` runs `surround-store` (`sr_store.c`), which copies albums
to `/usr_data/g80/store/surround/` and removes them, with the platform's `g80_jukebox.h`; `sr_car.py` opens the car's Sound screen and asks whether the car is on.

## Build, test, release

Clone it beside `g80-platform`; macOS with `brew install llvm lld ffmpeg`. `./test.sh` tests on the Mac, `./package.sh` builds
`dist/surround-<VERSION>.g80pkg`, `tests/emulator_*.sh` run in the platform's emulator with your own firmware dump. A tag `v<VERSION>` makes the
release; then `tools/g80source.py add <asset URL>` in `g80-source`.

## Licence

MIT. The voice of the sound check is made with [Piper](https://github.com/OHF-Voice/piper1-gpl) and the `ljspeech` voice from
[piper-voices](https://huggingface.co/rhasspy/piper-voices) (MIT), trained on the [LJ Speech](https://keithito.com/LJ-Speech-Dataset/) recordings
(public domain); `tools/make_sounds.sh` makes the files again.
