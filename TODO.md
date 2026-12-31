# Open

- **Car, 0.12.0:** Store in Jukebox works in the emulator. In the car: how long does an album take while music plays, does the music ever stutter
  meanwhile (`SLOW_MS` in `sr_store.c`), and does the car's Jukebox screen show the space as used?
- **Car, 0.11.0:** Suggestions, More Like This and Autoplay work in the emulator (143 albums: 0.1 s for the index, 0.1 s for each mix). To hear in the car: is
  there a gap or a click where the album ends and Autoplay begins, and where "Play Similar Songs" puts a mix behind the song that is on?
- Limits to judge by driving with it: a song counts as heard after 90 s or half of it, as passed over when skipped after 2 to 45 s (`HEARD_S`, `PASSED_S`
  in `surroundd.py`); how much that moves an album: `by_taste` in `sr_suggest.c`.
- **Car, 0.9.0:** New in the main menu: the albums put on the card last come first (emulator: a FAT card with dates of its own; the limits, 20 albums and
  60 days beside the newest, are `SR_NEW_MAX` and `SR_NEW_DAYS` in `sr_lib.h`).
- **Car, 0.8.0:** moving within a song with the dial **works (owner, 2026-12-30)**. Not commented on: 5 s a click, 10 s after 4 fast clicks, 20 s after 12 (`seek_turn` in `surround.c`; fast:
  less than 160 ms between two), does the amplifier play on without a click after each move.
- **Car, 0.4.0:** "SiriusXM" by voice over our music gets the sound; a cancelled command gives ours back; `sound_log.txt` on the card says what
  happened.
- **Car, 0.5.0:** Minimize in the side menu (emulator: the music plays on, the tile opens Now Playing again).
- **A lost iPhone may stop us (seen once, 2026-12-23):** when the cable drops, CarPlay lets the iPhone go back to the car for a moment. The car took it
  for an iPod and switched to it (source 0x41), then to FM (0x10). For us that is a source chosen by the driver, so the music stops. The second drop of
  the same drive did not do it. `sound_log.txt` of the next drive shows it; then: 0x41 that is gone (0x00) within seconds is not the driver's choice.
- **Car, 0.2.0:** resume after the start (emulator: after a power cut with our music on, the unit ends at source 0x00, nothing, and we go on 20 s
  later; what does the car set, and when?), Sound Settings, Cover Flow's speed: the app's log
  says "cover flow: N frames, drawing X ms, N late", the launcher's log "going on by itself: ...".
- **A converter app would be nice** (owner, 2026-12-23; a note, nothing is to be built yet): on the computer, drop in discs or files, see covers
  and titles, get `Surround/` folders on the card. `tools/surround_pack.py`, `tools/flowgen.c` and `tools/flow_card.py` do the work today.
- Not in the emulator: any S/PDIF output, the `iec958` device with the "not audio" flag, the level of the stereo mix.
- **Car:** SEEK on the wheel and the panel = next / previous song, whatever is on the screen (launcher 1.13.0 sends it to the app that has the
  music; older ones leave it to the car). Held, it does nothing more: winding would be nice.
- Converter: titles of discs come from `list.json` by hand or by iTunes id. They can be read from the picture
  (take frame 20 or later: the first one often shows the song before) and look them up; compare lengths. A disc's own labels can be wrong
  (Rumours: Songbird and Silver Springs are swapped).
