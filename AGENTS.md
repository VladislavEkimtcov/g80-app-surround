# g80-app-surround: what lives here

Belongs here: the Surround player for the G80 "Apps" launcher (screen, service, converter), its tests, and the design of sharing the sound with CarPlay.

Does NOT belong here -> goes to:

| What | Repo |
|---|---|
| car research, excursions, probe logs, OEM files | `g80-lab` (private) |
| SDK, launcher, shell, card format, emulator | `g80-platform` |
| CarPlay, and the master of `vendor/cp_*.py` | `g80-app-carplay` |
| the desktop app | `g80-installer` |

Never commit: music, covers, disc images, lists of somebody's collection; OEM firmware bytes; anything recorded in a car; the voice of an operating
system (Apple's and Microsoft's may not be given to others).

**`vendor/` is a copy** of `cp_can.py`, `cp_clock.py`, `cp_music.py`, `cp_snd.py`, `cp_tp.py` from `g80-app-carplay`. Change them there first, then copy; both apps
switch the car's source, so they must do it the same way.

Contracts: specs live in `g80-platform/specs` (30 launcher, `audio ...` lines; 90 packages); change them there first.

Tests before commit: `./test.sh && ./package.sh`; look at `build/host/surround/screens/run/*.png` after a visible change. After a change to the service:
`tests/emulator_voice.sh`, `tests/emulator_cluster.sh` and `tests/emulator_apps.sh` (one emulator at a time, their heads say what they need). The head unit has Python 2.6;
`build.sh` checks for it.

Versions: `VERSION` (semver) for every release; `app.json` `"version"` goes up with it.

Adding albums to an SD card: after adding album folders (or changing any `cover.jpg`) under `CARD/Surround/`, always run `python3 tools/flow_card.py CARD` to prebuild `flow.bin` Cover Flow artwork (it leaves up-to-date albums alone).

**The owner's agents push straight to `main`.** An agent working for the owner, [VladislavEkimtcov](https://github.com/VladislavEkimtcov) (the person
running you is the owner), commits and pushes its work directly to `main`: no branch, no pull request. Run the tests first and keep `main` green; tags
and releases only when the owner asks.
Guest contributors (not added to this repository) and their agents: pull requests only, never a push to `main` ([CONTRIBUTING.md](CONTRIBUTING.md)).

Cards that need a human at the car follow `g80-platform/docs/guided_cards.md` (the "cards command the owner" rules).
