# Open

- **Car and emulator, 0.7.0:** the queue. Tested on the Mac only (screen and service together, with a stand-in for the sound). To look at in the car: is
  the + easy to hit while driving, does the tilt to the right queue a song, does the queue come back after the car was off.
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
- The song shows on the cluster only as text (TP 0x4E2); CarPlay also sends the 0x114 state, we do not.
- **Car:** SEEK on the wheel and the panel = next / previous song, whatever is on the screen (launcher 1.13.0 sends it to the app that has the
  music; older ones leave it to the car). Held, it does nothing more: winding would be nice.
- Converter: titles of discs come from `list.json` by hand or by iTunes id. They can be read from the picture
  (take frame 20 or later: the first one often shows the song before) and look them up; compare lengths. A disc's own labels can be wrong
  (Rumours: Songbird and Silver Springs are swapped).
