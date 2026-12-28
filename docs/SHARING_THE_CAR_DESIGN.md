# Sharing the car: sound, microphone and screen between apps

Design of 2026-12-23. **Built: steps 1 to 7** (Surround 0.2.1 to 0.3.1, launcher 1.11.0, CarPlay `04a1212`: its spec 80 §11.7 says where it differs), checked together in the emulator, first drive with all three 2026-12-23. Read §8a with §3: corrections after a review. It replaced an earlier sketch; what changed is in §9.

Read against: g80-platform `a2c1608` (launcher 1.10.0), g80-app-carplay `11aa1f7` (1.7.1 and later work on main), this app `530b762` (0.2.0).

**Marks.** [M] measured in the car, or heard there by the owner. [C] read in our code. [F] read in the factory firmware. [A] assumed, not proven.
**Paths.** `L/` = `g80-platform/core/launcher/`, `CP/` = `g80-app-carplay/`, `SR/` = `g80-app-surround/`.
**Reserved.** `CP/cp_snd.py`, `CP/cp_music.py`, `CP/cp_siri.py` belong to the CarPlay session. Steps 1 to 6 do not touch them; step 7 lists what is needed there.

**The design in five lines**

1. The launcher decides who may play and who may speak. It opens no device and sends nothing to the car.
2. The apps keep doing the work, with the code that is already proven. Each asks first, over the service line it already has.
3. What the driver chose last is heard. A start nobody asked for never takes the sound from an app.
4. Directions, Siri and calls interrupt music; they do not end it.
5. CarPlay stays alive, out of sight, when another app is opened.

## 1. What the driver gets

"Now" is what the code does today. "Step" is the step of §6 that brings the wanted result. No row needs an action or a setting.

| # | Situation | Wanted | Now | Step |
|---|---|---|---|---|
| 1 | Surround plays, CarPlay's map in front, a direction comes | music stops for the sentence, then goes on where it was | silent for the sentence [C]; may stay silent, nobody sends the source again (§3.6) | 1, then 6 |
| 2 | The same with the factory map, or any car screen, in front | the same | the same | 1, 6 |
| 3 | CarPlay runs, the driver opens Surround | CarPlay goes on out of sight: route, HUD, phone session | **CarPlay is ended**, toast "CarPlay closed" [C] `L/host.c:140-146` | 3 |
| 4 | Surround is open, the phone is plugged in | CarPlay comes to the front, Surround plays on | refused, `busy app surround` [C] `L/svc.c:369` | 2 |
| 5 | On plug-in the phone starts its music by itself while Surround plays | Surround plays on; the phone is paused | CarPlay takes 0x61, finds the device busy, gives the source back; Surround reads that as "the driver chose the radio" and stops; CarPlay's next try wins [C] `CP/cp_music.py:823`, `SR/surroundd.py:760` | 6 |
| 6 | Driver presses play on the phone or in CarPlay, Surround plays | phone music; Surround stops and keeps its place | as row 5 | 6 |
| 7 | Driver presses play in Surround, phone music plays | Surround; the phone is paused | Surround finds the device busy three times and gives the source back; CarPlay reads that as the driver's choice: **both stop**, the radio plays [C] `SR/surroundd.py:844`, `CP/cp_music.py:806` | 6 |
| 8 | Phone call or Siri during Surround | music silent, microphone on; music goes on after it | opens over Surround; the source is not sent again after it | 1, 6 |
| 9 | The phone rings during Surround | the ring is heard, the music waits | the ring is played like music, so as row 5 [C] `CP/cp_music.py:456` | 8 (until then: no ring, §8) |
| 10 | The car's own phone, voice key, Bluetooth Siri | the car wins at once; music goes on after it | works [C] `SR/surroundd.py:751` | – |
| 11 | The factory map speaks | music waits, then goes on | works [C]; `0x00` is brought back by MICOM itself [M] | – |
| 12 | Driver selects FM, SiriusXM, USB, Bluetooth | the car's source plays; our app lets go, the phone is paused | works when the car sends a source [C]; **not** when the driver asks for the source the car thinks is on (§3.8) | 1 records, 8 |
| 13 | A disc is the car's source | our apps do not take the sound | works [C] `SR/surroundd.py:872` | – |
| 14 | Reverse camera | picture as ever; sound unchanged | picture works [M]; sound [A] | – |
| 15 | Ignition off and on | what played goes on | works for Surround [C]; the grant is kept | 5 |
| 16 | Start of the car: Surround resumes, the phone is plugged in too | Surround, if it was the last thing the driver chose | a race, then row 5 | 5, 6 |
| 17 | Apps icon pressed while both run | the app that was in front last | the only app that is open; the other was ended | 3 |
| 18 | BACK, HOME | as today | BACK in Surround's first level closes its screen, the music goes on; HOME is the car's | – |
| 19 | CarPlay tile in Home > Media, Surround plays | a tap is the driver's choice: CarPlay opens and plays | `busy app surround`, or row 5 | 2, 4, 6 |
| 20 | A game is open, the phone is plugged in | the game stays (§8, question 1) | the same | – |
| 21 | Card pulled out | silence, then the car's source, in about 1 s | the services are killed; `cp_snd.py` survives and gives the source back [C] `L/svc.c:478-494`, `CP/cp_snd.py:302` | – |
| 22 | An app crashes while it has the sound | the car's source is back; a waiting app gets its turn | the source is given back [C]; nobody else is told | 4 |
| 23 | An app hangs while it has the sound | another app's turn comes within 5 s | waits for ever | 4, 7 |
| 24 | SEEK on the wheel | next and previous of what is heard | built 2026-12-27: the launcher (1.13.0) gives it to the app that has the music (`g80-platform/specs/30_launcher.md` §12) | 8 |
| 25 | Song title on the cluster | the title of what is heard | both write the same field | 5, 6 |

## 2. Rules, and one decision for each conflict

| Conflict | Decision | Why |
|---|---|---|
| Two apps want to play | The driver's newest choice wins | It is what a car radio does |
| An app starts by itself (`auto`) | Never takes the sound from another app | Nobody asked for it |
| Speech or a talk during music | The music waits and goes on | The driver chose the music, not its end |
| Speech over 5.1 | Silence for the sentence, no mixing | The bitstream reaches the amplifier undecoded; there is nothing to mix into |
| Two apps want to speak | First come; the second is told `busy` | One speech device, one microphone. Only CarPlay speaks today |
| The car speaks, listens or gets a new source | The car is always first; the app lets go | The car does not ask us, and must not have to |
| Who sends the source again after a channel closes | The app with the music; if there is none, the app that closed the channel | Exactly one sender, so no stale value can be the last |
| Microphone | Granted with the speech output, as one thing | It has no signal unless `0x01` is open [M] |
| Refused `auto` music | CarPlay presses Pause on the phone | Else the phone's song runs on unheard |
| Music ended by another app | Stays stopped, also at the next start | The driver replaced it |
| A new app is opened | A running CarPlay is kept, out of sight; a music app loses only its screen | Ending a route is never what was meant |
| Apps icon | The app that was in front last | Simple, and what one expects |
| Phone plugged in over Surround's screen | CarPlay covers it | Plugging in is an act of the driver; the music does not stop |
| Cluster text | Only the app with the music writes, and clears it before it lets go | One field |
| No answer, or an old launcher | Do what is done today | Never worse than now |

## 3. Sound: the protocol

### 3.1 The launcher only decides

It gets a new file, `L/audio.c`: two slots, some timers, no device, no D-Bus. Reasons:

* It is one thread that must never wait [C]; a D-Bus call to MICOM can.
* Giving the source back after a crash already works, without the launcher: `cp_snd.py` runs in its own session (`CP/cp_snd.py:302`), survives a kill of its app's group, and cleans up when its input ends (`:342`). If the launcher owned the source, its own crash would leave the car silent.
* It lives on the unit; the apps live on the card. An app can be corrected without touching the unit.
* There is one writer at a time anyway, because only the app with the grant writes.

**So "one place that knows what is on" is split in two:** the launcher knows *who* has the sound. That app knows *which source*, from the car's log. The launcher never needs the number.

### 3.2 Knowing that the launcher can do it

The launcher sets `G80_AUDIO=1` for each service (`svc.c spawn`, beside `G80_SERVICE=1`) and each app (`host.c host_spawn`). No question, no timeout. Without the variable an app sends no `audio` line at all: an old launcher only logs unknown lines and never answers [C] `L/svc.c:406`.

### 3.3 Lines

On the service line (`g80svc/1`, fd 3), UTF-8, one line each, as the existing ones.

| Service → launcher | Meaning |
|---|---|
| `audio want music driver` | the driver pressed play |
| `audio want music auto` | the phone began by itself, or play goes on after the start |
| `audio want speech` | a direction or a message: seconds |
| `audio want talk` | Siri, a call, a voice app: speech output **and** microphone |
| `audio held` | answer to `hold`: only silence leaves the app now |
| `audio done music [why]` | player closed, source given back, cluster text cleared |
| `audio done voice [why]` | channel closed, microphone closed, source sent again if that was ours to do |

| Launcher → service | Meaning |
|---|---|
| `audio yes music` | take 0x61 and play |
| `audio yes speech own` / `other`, `audio yes talk own` / `other` | open the channel. `own`: no app has the music, so you send the source again after closing. `other`: the app with the music will |
| `audio no music <why>`, `no speech`, `no talk` | not now. `busy`: another app has it. `taken`: a newer request replaced yours. `voice` (music only): somebody speaks; ask again in a second if you still want it |
| `audio hold` | to the app with the music: be silent, keep your place, keep 0x61, answer `held` |
| `audio go` | the voice is over: send 0x61 again and play on |
| `audio stop music <app>` | another app was chosen: let go, answer `done music` |

`why` is one word, for the log only: `car` (the driver chose a source of the car), `end`, `phone-gone`, `device`.

Promises of the launcher:

1. Each `want` gets one `yes` or `no`, within 5 s. (CarPlay's relay gives up after 5 s [C] `CP/cp_music.py:347`.)
2. `yes music` comes only after the last app said `done music`, or 1 s after it died.
3. `yes speech|talk` comes only after the music app said `held` or `done music`, or 1 s without an answer.
4. `go` comes only after `done voice`, or 1 s after the speaker died.
5. While a voice is on, nobody is told to start music: the answer is `no music voice`.
6. `own` can be corrected: if the music app goes away during a voice, the speaker gets `yes … own` again.

Duties of an app: hold nothing without a `yes`; ignore `hold`, `go` and `stop` when it holds nothing (lines can cross); never say `done` before it is true; keep reading fd 3 while it waits.

### 3.4 States

Music slot: `FREE`, `ON`, `HOLDING` (hold sent), `HELD`, `STOPPING` (stop sent), and at most one waiting request. Voice slot: `FREE`, `WAIT`, `ON`. "Settle" = 1 s after a death, in which `cp_snd.py` cleans up; nothing is granted.

**Music slot**

| Event | FREE | ON | HOLDING | HELD | STOPPING |
|---|---|---|---|---|---|
| `want music driver`, other app | `yes`; a voice is on: `no music voice` | `stop` to the holder; the request waits → STOPPING. The holder's own app speaks just now: `no music voice` | `no music voice` | `no music voice` | the newest waits; the older gets `no music taken` |
| `want music auto`, other app | as above | `no music busy` | `no music busy` | `no music busy` | `no music busy` |
| `want music`, the holder | – | `yes music` | nothing; `go` will come | nothing; `go` will come | waits like another app |
| `held` | ignored | ignored | → HELD; voice gets `yes … other` | ignored | ignored |
| `done music` | ignored | → FREE | → FREE; voice gets `yes … own` | → FREE; speaker gets `yes … own` again | → FREE; a waiting voice gets `yes … own` and the waiting music `no music voice`; no voice: the waiting music gets `yes` |
| holder died or lost its line | – | → FREE after settling | the same, then as `done music` | the same, then as `done music` | the same, then as `done music` |
| a voice is wanted by another app | – | `hold` → HOLDING | – | – | the voice waits for `done music` |
| a voice is wanted by the holder itself | – | stays ON; `yes … other` at once | – | – | the voice waits for `done music` |
| the voice is over | – | – | `go` → ON | `go` → ON | – |
| time is up | – | – | 1 s: as `held`, logged | – | 3 s: the service is killed (SIGKILL), then as "died" |

A request that arrives while the slot settles waits for the rest of that second.

**Voice slot**

| Event | FREE | WAIT | ON |
|---|---|---|---|
| `want speech` | music free: `yes speech own`; else as in the music table → WAIT | same app: nothing new; other app: `no speech busy` | same app: `yes` again; other app: `no speech busy` |
| `want talk` | the same | same app: becomes a talk; other app: `no talk busy` | same app: becomes a talk, `yes talk`; other app: `no talk busy` |
| `done voice` | ignored | → FREE; `go` if a hold was sent | → FREE; `go` if a hold was sent |
| speaker died or lost its line | – | → FREE; `go` if a hold was sent | the same, after settling |
| 90 s of `speech` | – | – | logged, → FREE as if done (`cp_snd.py` closed the channel long before) |

A talk has no limit: calls last. Its end is certain anyway: the end of the service's line, or of the bridge (§3.7).

A service that closes its line while it holds something is stopped (`stop()`, TERM, then KILL). Today it "may run on without the channel" [C] `L/svc.c:645`; with the sound in its hands that is not good enough.

### 3.5 Who does what, in order

**A handover** (Surround plays, play is pressed on the phone). Estimated 1 to 3 s [A]; the radio may be heard for a moment (§8, question 3).

| | |
|---|---|
| CarPlay | `want music driver` |
| Launcher | `audio stop music carplay` to Surround |
| Surround | player closed (up to about 2 s [C] `SR/surroundd.py:201`), text cleared, `main 0`, waits for `ok main <base>`, then `done music` |
| Launcher | `yes music` to CarPlay |
| CarPlay | `base`, `main 1`, 0.3 s, then plays |

Always giving the source back in between costs a moment of radio. It keeps one simple truth: whoever takes 0x61 finds the car's own source in the log and has something to go back to.

**A direction** (Surround plays):

| About | |
|---|---|
| 0 s | CarPlay hears the first word (`audible voice`) and sends `want speech`; Surround gets `hold` |
| 0.5 s | Surround: 0.4 s of coded silence is out (its player holds 0.35 s [C] `SR/surroundd.py:63`), then `held` |
| 0.7 s | CarPlay: channel open, then the sentence from its beginning (3 s are kept [C] `CP/lib/cpaudio.c:58`) |
| end + 0.7 s | channel closed, `done voice`; Surround gets `go`, sends 0x61 again, plays on 0.3 s later |

The player and `hw:0,1` stay open during a hold, with coded silence, as they do today when the car speaks [C] `SR/surroundd.py:651`. So the amplifier keeps its lock and never gets half a burst. Speech uses another device, `plughw:0,0`.

| Thing | Opened and closed by |
|---|---|
| `hw:0,1`, source 0x61, cluster text | the app with `yes music`, through its own `cp_snd.py` |
| `plughw:0,0` and a mixed channel (`0x2A` today, `0x00` if the car proves it) | the app with `yes speech` |
| `0x01`, `plughw:0,0`, microphone `hw:1,0,3` | the app with `yes talk` |

### 3.6 The source, sent again, and checked

The fact: MICOM does not bring the source back when a mixed channel closes. The factory sends `0x0110 <source> 00` again 1 to 24 ms later, for each channel but `0x00` and `0x70` [M] 9 of 9, [F] (g80-app-carplay docs/54 §10). CarPlay does not send it, and SiriusXM stayed silent [M]. That the one causes the other is very likely, but no fix has been tried in the car yet [A].

**Rule.** Music app present: it sends 0x61, on `go`. No music app: the app that closed the channel sends the newest source in the car's log (with `own` never 0x61; without an arbiter it can be 0x61). Never both; `own` / `other` says which. If the launcher dies meanwhile, each `cp_snd.py` still closes and gives back its own.

**Is it really on again?** What can be known:

| Evidence | What it proves | Measured |
|---|---|---|
| log line `MICOM to MW(6) : 81 10 00 02 <src> 00` | MICOM took the command | 59 of 59 commands answered, 14 to 306 ms, mostly 112 [M] |
| first byte of the reply to `0x0212` (`82 12 …`) | the source MICOM thinks is on | equal to the newest `0x0110` in 19 of 22; the other 3 were a disc, `22` for `23` [M] |
| a line that proves sound from SiriusXM | – | **not found.** `AppXMAudio` can write `audioCHsetResponse tBAN (…) tSINK (…)` and `Send to UISH Mute Status …` [F]; neither is in ten car logs [M], and the first only repeats MICOM's answer |

So software can prove "MICOM has the right source", not "it is heard". The check, in `cp_snd.py` so that it also runs after a crash (step 7): 0.5 s after giving back or sending again, ask `0x0212`. The answer is still `61` although another source was sent → send once more, once only. Any other source → the driver chose it meanwhile → leave it. A disc is not checked. One line each way: `ok back 0xb0` or `error back 0xb0 is 0x61`.

It would probably **not** have caught the silent SiriusXM: MICOM may have said `b0` all the time [A]. The cure for that is the resend itself. What to record, by itself, for 10 s after each close: all `MMus` lines, the UISM lines `AM-MixedAudioPathChange` and `AM-MAudioPathChange`, all `AppXMAudio` lines, and one `0x0211` (volumes) before and after. One guided card can then ask on the screen "Is SiriusXM playing?" with two buttons.

### 3.7 The microphone, and recovery as a rule

**Microphone.** `talk` is one grant for three things: channel `0x01`, the speech output, the microphone. They open together and close together. Granting them apart would allow useless states: a microphone without a signal, or a talk nobody hears. A later app that only records asks for `talk` too, since `0x01` silences the music in any case. The car comes first: when it opens a microphone channel itself, `cp_siri.py` sees it in the log and lets go, as today; it then says `done voice car`.

**The rule.** *However an app ends, its channel is closed, its microphone let go, the source is on again, and the next app gets its turn.*

| What happens | Who acts | Within | State |
|---|---|---|---|
| normal stop | the app, then `done` | 3 s | exists; `done` is new |
| app, service or receiver crashes, or is killed | its `cp_snd.py`: channels, text, source. Launcher: slot free after 1 s | 1 s | first part exists [C] `CP/cp_snd.py:216` |
| phone gone | the receiver ends its session as today; the bridge says `done` | 8 s at most | bridge is new |
| card pulled | the launcher kills the service's group; `cp_snd.py` is already in memory and lives in its own session | 1 s | exists; the emulator must show it for both apps |
| launcher crashes | services die with it (`L/svc.c:249`); each `cp_snd.py` gives back | 1 s | exists |
| speaker hangs | `cp_snd.py` closes the channel 15 s after the last renewal [C] `CP/cp_snd.py:57`; the bridge gives up after 8 s without a beat | 15 s | first part exists |
| music app hangs | noticed when another app wants the sound: 3 s, then killed. If nobody does: `cp_snd.py` lets go 20 s after the last `beat` | 20 s | step 4; `beat` in step 7 |
| `cp_snd.py` itself is killed | its parent starts it again and says `again <source>` and "close" | 2 s | **a gap today:** a new one cannot close a channel an old one opened (`CP/cp_snd.py:147`), and the relay believes that the source was given back (`CP/cp_music.py:704`). Step 7 |
| player hangs in the driver | killed after about 2 s [C]; the device can stay busy; the next app gets `yes`, fails to open, says `done music device`, the radio plays | 10 s | exists |

After step 7 the worst case in each row is the car's own source. Before it, two rows can end in silence until the driver selects a source: `cp_snd.py` itself killed, and a hung music app while nobody else asks for the sound.

### 3.8 When the car itself decides

The app with the music reads the car's log, as both do today (`SR/surroundd.py:717`, `CP/cp_music.py:835`). A different source: stop, `away`, `audio done music car`. The launcher does not read the log: that would be a second copy of careful code, in C, on the unit, where it is hardest to correct.

**A trap found in the car's logs.** Asked for the source it thinks is already on, UISM sends **no** `0x0110` at all (16 of 17 times [M]). It does not know about our 0x61. So: SiriusXM is on, Surround takes over, the driver presses SiriusXM → perhaps nothing happens and Surround plays on. (RADIO on FM steps the band, which does send one; seen in the emulator.) The log still shows the request: `MainAudioPathChange --> ucAvModeState[x], m_ucCurrentMicomAVMode[x]` with both numbers equal. But the same line also comes when nobody pressed anything. Step 1 only *records* it, with what came before it. Step 8 acts on it once the difference is known. Until then Stop in Surround gives the car's source back.

### 3.9 The bridge inside CarPlay

CarPlay's sound decisions are not made in its service. They are made in the receiver, a root process that exists once per phone session [C] `CP/lib/x15_live.py:1251`. The receiver has no line to the launcher. So:

* `cp_service.py` listens on `/tmp/g80carplay_audio.sock` (mode 0600, only its own user and root) and passes `audio …` lines both ways. It decides nothing. The receiver sends `beat` every 2 s.
* The receiver's line ends, or 8 s without a beat: the service says `done` for what was held.
* The launcher asks `hold` or `stop` and no receiver is there: the service answers at once.
* The receiver does not answer a `stop` in 2.5 s: the service says `done music device` and closes the socket, which tells the gate to let go. The launcher can kill the service but not the receiver (root, another process group). If the receiver hangs for good, the next app finds the device busy, says so, and the car's source plays.
* The bridge cannot be reached: directions, Siri and calls go on after 1.2 s without a grant; music is not taken for 10 s, then as with an old launcher.

**The relay and Siri need no change for this.** Both talk to `cp_snd.py` through an object with four methods: `start`, `put`, `alive`, `close` [C] `CP/cp_music.py:360`, `CP/cp_siri.py:143`. A new file, `CP/cp_share.py`, puts a gate in between:

| The relay or Siri says | The gate does |
|---|---|
| `main 1`, no grant | asks for music. `yes` → passes it on. `no music voice` → asks again every 0.5 s for 4 s. Any other `no` → answers `refused main: another app plays`, which makes the relay give up quietly [C] `CP/cp_music.py:699-701` |
| `main 1`, granted | passes it on (the relay takes the source back after a voice command) |
| `main 0` | passes it on; at `ok main <base>`, or after 1 s: `done music` |
| `away` | passes it on; `done music car` |
| `text …` | passes it on only while granted |
| `say 1` / `mix 1` | asks for speech / talk, passes it on at `yes`; later ones are renewals and pass |
| `say 0` / `mix 0` | passes it on; at `ok say 0` / `ok mix 0`: `done voice` |
| `again …` (step 7) | passes it on after `own`, drops it after `other` |
| anything else | passes it on |

The relay waits up to 3 s for the prompt channel and 5 s for the source [C] `CP/cp_music.py:347, :747`, so an answer that comes later than today is no fault to it.

`auto` or `driver`: *auto* = the first music within 30 s after the phone's session came up, without a touch, key, knob, wheel button, Siri or tile tap since then; also each `audioType alert`. All else is *driver*. After `no music busy` the gate presses Pause on the phone (`music_pause`, `CP/lib/x15_live.py:718`), but not for an alert.

## 4. Screen

### 4.1 CarPlay stays alive beside another app

* Today there is one `hosted` record, `G.app`. A parked app is ended when another opens [C] `L/host.c:140-146`.
* New: `G.side`, a second record. Opening an app while a **resident** app is parked moves that one to the side. It keeps running: route, HUD, phone session, directions. Its picture is already off, viewer and decoder are dropped at `bg` [C] `CP/cp_engine.py:1624-1632`.
* At most one app on the side and one in front. Only `"resident": true` apps can be kept; today that is CarPlay alone. Others close as now [C] `L/host.c:409`.
* The front app closes → the side app is the parked app again, exactly as today.
* The side app's tile is tapped, its service sends `open`, or it sends `want-fg` → it comes to the front. The app in front is closed if it is not resident, else it takes the side.

**Memory.** The unit has 2 GB (`MemTotal` 2,062,992 kB [M]); the emulator has 1 GB. The launcher's own log shows 815 to 1448 MB free when an app was opened in the car [M]. CarPlay asks for 30 MB, Surround for 1. So memory is not the limit. Guard: keep the side app only if the new app's `min_free_mb` + 100 MB is free; else end it with the toast, as today.
**Processor.** CarPlay out of sight decodes no video. Surround passes finished bitstreams to `aplay`. Both together were never measured [A]. The launcher writes free memory and the load to its log at each move to and from the side.

### 4.2 Who may come to the front

| Asked by | Situation | Result |
|---|---|---|
| a service's `open` (plug-in) | the app in front has a running service of its own and is not resident (Surround) | its screen closes, its service plays on; the asking app opens |
| the same | an app without a service (a game) | `busy app <id>`, as today |
| the same | Settings, a dialog, an open that is starting | `busy …`, as today |
| `open driver` (the tile in Home > Media was tapped) | any app is open | that app closes, or goes to the side; the asking app opens. The driver's finger asked for it |

`open driver` is sent only with `G80_AUDIO=1`: an old launcher does not know it and would not answer (6 s lost [C]).

### 4.3 Apps icon, BACK, HOME

* **Apps icon:** what was in front last, app or grid. This is today's behaviour (`SH_FG`, `L/launcher.c:241-247`); with the side place it stops ending the other app. On the grid the state lines of the tiles show what runs, as now.
* **BACK and HOME** do not change. In Surround's first level BACK closes its screen and shows the grid; the music goes on, CarPlay is the parked app again.
* **Nothing can trap the screen:** no new screen, window, grab or question is added.
* **Ignition off** (events 801 and 3211) closes the front app as today [C] `L/launcher.c:264-272`, and the side app too. Services run on.

## 5. Old and new together

New means: launcher with `G80_AUDIO`, CarPlay with `cp_share.py`, Surround with the asking. "As today" is never worse than now.

| Launcher | CarPlay | Surround | Sound | Screen |
|---|---|---|---|---|
| old | old | old | today | today |
| old | old | new | today, and the source is sent again after a direction, Siri or a call (step 1) | today |
| old | new | old | today | today |
| old | new | new | as "old, old, new" | today |
| new | old | old | today | new |
| new | old | new | as "old, old, new". Surround is always granted; CarPlay's relay still takes 0x61 unasked | new |
| new | new | old | today: CarPlay is granted, then finds the device busy | new |
| new | new | new | all of §1 | new |

`requires_core` stays 1.6.0 for both apps: all of this is optional and found at run time. Versions, unless something is released in between: launcher 1.11.0, Surround 0.2.1 (step 1) and 0.3.0, CarPlay the next minor.

Until step 6 is on the card: with CarPlay's "Enable audio relay" off (its default), Surround music and CarPlay directions work together after steps 1 and 3. With it on, row 5 of §1 remains.

## 6. Steps

Each step can be shipped alone and leaves everything working. Order: most value for the least risk first. Spec changes go into the same change, as `g80-platform/AGENTS.md` asks.

### Step 1. Surround sends its source again (Surround 0.2.1)

Smallest change. It should cure rows 1, 2 and 8 with today's CarPlay; whether 0x61 needs the resend as SiriusXM does is not known (§8), and sending it costs nothing.

* `surroundd.py` `Engine._car`: a mixed channel closed (`kind == 'mix'`, off), not `0x00` or `0x70`, `self.ours`, none other open → `self.reassert_at = now + REASSERT_S`. `tick` already sends `main 1` from there. It does not count as a "fight". If the car's own resend follows, the time is simply set anew.
* `CarLog`: new kind `same` for the UISM line of §3.8. `Engine._car` only logs it: the numbers, the last channel, seconds since the last key or channel. At most 50 lines a run.
* Log: `channel 0x2a closed: source sent again`.

### Step 2. A plug-in may cover a music app (launcher)

* `svc.c` `req_open`, before `L/svc.c:369`: another app is active, not resident, and `svc_alive(a->m.id, a->m.root)` → `host_close("its music goes on")`, no toast, then go on as with no app open.
* `specs/30_launcher.md` §10: the `open` rule.

### Step 3. The side place (launcher)

* `launcher.h` `lstate`: `hosted side;`.
* `host.c`, new: `side_put()` (parked `G.app` → `G.side`), `side_back()` (`G.side` → parked `G.app`), `side_front(why)`, `on_side_line()` (accepts `title`, `menu-label`, `want-fg`, `log`; ignores the rest, as for a parked app).
* `host.c`, changed: `host_open` (guard, `side_put` instead of the close), `host_close_impl` (at its end `side_back`), `host_pollfds` / `host_io` (two fds), `host_reap`, `host_kill_root`, `host_kill_all`, `host_idle`, `host_app_alive`, `host_lang`, `host_parked`, `host_timers` (no ping to the side).
* `launcher.c`: `pump` (`p[5 + L_MAX_SVC]`), `begin_quit`, the power-off events, state keys `side`, `sideapp`. `svc.c` `req_open`: own app on the side → `side_front`. `appop.c:176`: also an app on the side. `ui.c`: a tile tap on it; its state line.
* The record is moved by copying. Check first that no pointer into `hosted` or `chan` is kept elsewhere.
* Spec 30 §5 and §5.1.

### Step 4. The arbiter (launcher)

* `audio.c` (new, about 300 lines), `audio.h`: `audio_line(slot, args)`, `audio_gone(slot)`, `audio_timers(now)`, `audio_state(key, out, n)`. Slots are indexes of the service table.
* `svc.c`: `on_line` (`audio ` → `audio_line`; `open driver` → `req_open(s, 1)`), `spawn` (`G80_AUDIO=1`), `svc_io` (end of line while holding → `stop()`), `svc_reaped` and `free_slot` (→ `audio_gone`), new `svc_say(slot, line)` and `svc_kill(slot, why)`.
* `host.c` `host_spawn`: `G80_AUDIO=1`. `launcher.c` `timers`: `audio_timers`. `build.sh`: `audio` in `SRCS`.
* Log lines with `g80_log`, not `svc_log` (that stops after 200 lines a run [C] `L/svc.c:42`), at most 1000 a run: `audio: music surround (driver)`, `audio: speech carplay over surround, silent after 430 ms`, `audio: go surround after 5210 ms`, `audio: surround did not let go in 3 s: killed`.
* Spec 30, new §11, with the tables of §3.3 and §3.4.

No app uses it yet, so nothing changes for the driver.

### Step 5. Surround asks (Surround 0.3.0)

* `surroundd.py` `main`: with `G80_AUDIO=1` give the engine `ask`; lines that start with `audio ` go to `Engine.on_share`, the rest to `card.answer` as now.
* `Engine`: `grant` (none, asked, yes), `by` (`driver` from `command`, `auto` from `restore` and `_auto`).
  * `_claim`: no grant → ask and wait. No answer in 5.5 s → go on as today. `no music voice` → stay in `wait`, ask again each second. Any other `no` → stop, note `app`.
  * `restore`: when it will go on by itself, ask at once, before the car's source has settled. So the resumed music is first, and a phone that starts by itself is second (row 16). `_auto_end` without a start: `done music end`.
  * `on_share`: `hold` → `share_held`; `go` → off, `reassert_at = now`; `stop` → `_stop()`, note `app`.
  * `tick`: `share_held` is part of `held`; 0.4 s after a hold, `audio held`.
  * `_let_go`: after `main 0` wait for `ok main` with the car's source, or 1 s, then `done music`. `_car`, driver's choice: `done music car`. `_begin` and `_output_ended`, device: `done music device`.
* `surround.c`, note `app`: "Another app is playing. Press play to come back."
* `snapshot` needs no change: a stopped player is saved as stopped, so it does not resume at the next start.

### Step 6. CarPlay asks, without the reserved files

* `cp_share.py` (new): `Share` (socket, thread, beat, reconnect), `SndGate` (§3.9), `attach(share, part)`, which sets the gate as `part.snd` and as the receiver of `cp_snd.py`'s answers (`snd.on_line`). **The gate must hold no lock while it calls the relay:** the relay calls `put` with its own lock held.
* `cp_service.py`: `AudioBridge` (a thread for the socket, because `Chan.request` can wait for seconds); a lock in `Chan.send`; `on_other` gives `audio …` to the bridge; `run` (`:908`, `:924`) stays alive also when only `NAVI` or `SIRI` is 1 (`cp_proto.SERVICE_KEYS`); the tile tap sends `open driver`.
* `cp_engine.py`: passes `G80_AUDIO` on as `X15_AUDIO`. Without it nothing is attached and the code path is today's.
* `lib/x15_live.py`: `music_relay` and `siri_start` call `cp_share.attach`; `touch`, `key_loop`, `wheel`, `siri_ask`, `tile_play` note the time of the last input; `music_open` notes `audioType alert`; for `stop`: take `MUSIC.lock`, call `_release()`, set `yielded_at`, then `music_pause()` (a proper method comes in step 7).
* As the music app CarPlay answers `hold` by letting go. No other app speaks today, so nothing more is built.
* `package.sh`: the new file. `specs/80_carplay.md` §10 and §11.

### Step 7. In the reserved files, by the CarPlay session

Exactly this is needed, in this order:

1. `cp_snd.py`: a new line `again SRC MUTE`: send `0x0110` with that source, take nothing, 0x61 allowed. Used after `say 0` and `mix 0`. **It must be its own line, not hidden inside `say 0`,** so that the gate can drop it after `other`.
2. `cp_snd.py`: `say 0` and `mix 0` always send the close, also when this process did not open the channel.
3. `cp_snd.py`: the check of §3.6, also at the end of its input.
4. `cp_music.py`: `Relay.let_go(why)`, public, for `stop`. After `gone`: start the helper again and send `again`.
5. `cp_siri.py`: open the microphone only after `ok mix 1`; ask for the talk already at `pre` (0.25 s) instead of the hold (0.5 s), so that Siri starts no later than today.
6. `cp_snd.py`, last: `beat`. Once one was seen, 20 s without any line = the end of the input.

Item 1 is the change that session already plans. It can come at any time, also before step 6: without a gate it sends what the log says is on now, 0x61 included. After step 7 copy `cp_snd.py` into `SR/vendor/`.

### Step 8. Later, each by itself

* The ring over another app's music: `cpaudio.c` `play 3` (the media lane through the speech player) and `want speech` for an alert.
* Directions on `0x00`, after the car has proven it. Only `cp_snd.py` changes. Our own `0x00` lines must be told from the map's, as `say_sent` does for `0x2A` [C] `CP/cp_music.py:838`.
* Act on §3.8. (SEEK for Surround: built 2026-12-27; the launcher itself has the wheel's buttons and sends `audio key next`.)

## 7. Tests

### Host

| Step | Where | Cases |
|---|---|---|
| 1 | `SR/tests/test_surroundd.py`, `Car` | `test_source_again_after_a_channel` (0x2A, 0x01, 0x08; not 0x00, 0x70; not while a second one is open; not when not ours), `test_same_source_is_only_logged` |
| 2 | `L/test.sh` | `svc_open_over_service`, `svc_open_busy` (must still pass: a game) |
| 3 | `L/test.sh` | `side_keep`, `side_front_closes`, `side_tile`, `side_open`, `side_want_fg`, `side_low_memory`, `side_pull`, `side_crash`, `side_poweroff`, `side_quit`, `side_uninstall` |
| 4 | `L/test.sh`, `testapps/tsvc.sh` with a new script mode (send, expect, wait) | `audio_free`, `audio_driver_takes`, `audio_auto_refused`, `audio_newest_waits`, `audio_speech`, `audio_speech_own`, `audio_same_app_talk`, `audio_no_music_in_voice`, `audio_held_timeout`, `audio_stop_kill`, `audio_crash_music`, `audio_crash_voice`, `audio_music_ends_in_voice`, `audio_lines_cross`, `audio_eof_holding`, `audio_pull`, `audio_speech_90s`, `audio_unknown`, `open_driver` |
| 5 | `test_surroundd.py`, new `Shared` | `test_asks_first`, `test_no_answer`, `test_refused_at_the_start`, `test_hold_and_go`, `test_stop_gives_back_first`, `test_driver_chose_says_car`, `test_without_the_variable` (no `audio` line at all) |
| 6 | `CP/test_cp_share.py` (new), `test_cp_service.py`, `test_rt.py` | each row of the gate's table with the real `Relay` and `Siri` and a scripted `cp_snd.py`; bridge: end, silence, no receiver, second receiver, foreign user; `auto` and `driver`; no variable = same lines as before |
| 7 | `test_cp_music.py`, `test_cp_siri.py` | `again` after `own`, not after `other`; close by a new helper; the check: still 0x61, right, driver changed it |

Run the Python ones under 2.7 too: the unit has 2.6.

### Emulator

The emulated MICOM answers `0x0212` with zeros (`g80-platform/emulator/micom_sim.py:90`). For step 7 it has to answer with the last source, plus a row in `emulator/SHIMS.md`.

| Step | Check (real launcher, UISM, MICOM manager, ALSA; `SR/tests/emulator_apps.sh` is the base) |
|---|---|
| 1 | Surround plays; open and close `0x2A` with `cp_snd.py`. The log shows `01 12 .. 2a 00`, then one `01 10 .. 61 00` |
| 2, 3 | CarPlay with a session, open Surround: the receiver's process number stays the same, HUD frames go on. Tap CarPlay's tile, press Apps, HOME, Apps. Pull the card with both running: no process left, card unmounted |
| 4, 5 | Two services ask in turn; kill -9 each while it holds; pull the card while it holds. Each time the last `0x0110` in the log is the car's source or the new app's 0x61, and all channels are closed |
| 6 | `audio_emulator_e2e.sh` still passes. New: Surround plays, the pretend phone sends a direction, music by itself, then music after a touch; a call; the CarPlay tile |

Never two processes on `hw:0,1`: a 0.1 s watch of `/proc/asound/card0/pcm1p/sub0/status` and the owner's process number during all of step 6.

### Only the car can show

Nothing is asked of the driver; all is in files on the card after a normal drive.

| Question | Where it shows |
|---|---|
| Does Surround sound again after a direction? | Surround's service log: `source sent again`, and no stop or new start in the next 20 s |
| Memory and load with both | `launcher.log`, side lines |
| How long hold, handover and return take | `launcher.log`, `audio:` lines |
| When does an iPhone start by itself after plug-in? | `music_last.txt`: stream times and the `auto` / `driver` decision |
| Does the driver ask for the source that is already on? | Surround's log, `same` lines |
| Is SiriusXM heard after a close? What does `0x00` do over 0x61? | needs one guided card: big buttons, 12 s each, default `no-answer` |

## 8. Risks, unknowns, questions

**Unknown until the car shows it.** Each has a fallback that keeps the car audible.

| Unknown | Fallback |
|---|---|
| What `0x2A`, `0x01` or `0x00` do over 0x61 while a bitstream plays. MICOM may not be able to lower it | It never has to: Surround sends coded silence before the channel opens |
| Whether 0x61 needs the resend | It is always sent; one more `0x0110 61` does no harm [A] |
| Whether our own sound on `0x00` lowers the car's source as the map's does | `0x2A` until it is proven |
| How soon a phone starts by itself; 30 s is a guess | Too short: Surround is replaced, press play. Too long: the first play needs a second press |
| Ring while Surround plays (steps 6 and 7) | the ring is not heard; the call shows in CarPlay. Its music is not ended |
| The arbiter has a fault | 1 s, 3 s and 5 s limits; an app without an answer acts as today; a killed service gives back; at most 5 restarts [C] |
| The car's log lags under load | the longest wait is 1 s; then the app goes on with what it knows |
| `G.side` disturbs the launcher's paths for closing | step 3 is its own release; a low `min_free` guard falls back to today's close |

Nothing is written to the unit's system partition. The launcher is updated by the usual Apps install.

**Questions for the owner.** The design goes on with the first answer if nothing is said.

1. *A game is open and the phone is plugged in.* The game stays; CarPlay waits for a tap. Or should CarPlay cover it?
2. *The phone's music replaced Surround. Next start of the car:* Surround stays stopped. Or should it come back?
3. *A handover lets the radio be heard for up to about a second.* Accepted for now, as the safe way. Avoiding it is possible later.
4. *Ring over Surround's music:* wanted soon (step 8), or is the picture enough?
5. An idea nobody asked for: a "bring my sound back" button in Apps, that closes our channels and sends the car's source again. Only if silence is ever seen after step 7. Today a short press of the voice key and cancel does it [M].

## 8a. Corrections after the review by the CarPlay session (2026-12-23)

These replace what the sections above say. Points 1 and 2 were shown by running the real relay with a fake clock.

| # | Wrong above | Right | Who |
|---|---|---|---|
| 1 | §3.9 "the relay needs no change" | A source line is the driver's choice only after **our own 0x61 has been seen in the log**; before that it only sets the source to go back to. Else the `main 0` of the app that lets go is read as "the driver chose the radio" and both stop. **Before step 6** | relay: CarPlay session. Surround: step 5 |
| 2 | Each gate says `done voice` for itself | The relay and Siri have two `cp_snd.py`, so two gates. `cp_share.py` keeps both lanes together and says `done voice` only when both are closed | step 6 |
| 3 | §3.4: the holder speaks itself: `yes … other` | `yes … own`, and `own` may send 0x61 again: nobody sends `go` to an app that was never held | step 4 |
| 4 | §3.6: check 0.5 s after giving back | It ends before `done music`, or is left out after `stop`: the next app may be on 0x61 already. After a crash it must fit into the second of settling | step 7 |
| 5 | §6 step 7 item 2: `say 0` / `mix 0` always close | Dropped: 0x01 and 0x2A are the car's own channels too. A separate line, sent once by the parent after its helper died, only if it had that channel open and the log shows no newer opening by the car | CarPlay session |
| 6 | §3.7: "first part exists" for a crash, a pulled card, the 15 s limit | There `cp_snd.py` closes the channel by itself and nobody sends the source again. It is told beforehand what is on (`now SRC MUTE`; after `other`: `now none`) and sends it itself | CarPlay session |

Smaller ones: an app may **withdraw**: `done music` or `done voice` from an app that only waits removes its request, and a `yes` that comes too late is answered with `done`.
The gate gives up after less than 3 s and sends nothing late (the relay and Siri know their own channel lines for 5 s only). The bridge says `done` only when the channel is
really closed, or 15 s after the last renewal. A resend waits while another mixed channel is open. A tap of the voice button that asked at `pre` says `done voice`.

## 9. What changed from the sketch

| Sketch | Now | Why |
|---|---|---|
| Every service has a line to the launcher, so the relay can ask | A bridge inside CarPlay | The relay lives in the receiver, not in the service; and the service ends itself when `CARPLAY_ON_PLUG`, `WARM_AT_BOOT` and `MUSIC` are 0 (`CP/cp_service.py:908`) |
| `audio yes channel`: the launcher names channel 0x2A | `yes speech own / other` | Channels are MICOM knowledge and may become 0x00; the launcher should not know them |
| One `audio want call`, one `done` | `talk` with the microphone; `done music` and `done voice` | CarPlay can have both at once |
| `audio no` also means "let go" | `no` refuses, `stop` ends | One word, one meaning |
| `hold` is not answered | `held` | Speech must not start into a running bitstream |
| `done` within 1 s, then the player is ended | 3 s, then the service is killed | Closing Surround's player can take 2 s |
| The launcher reads the car's log and the apps' copies go | The apps keep reading it | Proven code; the launcher stays small and never waits |
| Row 7, Siri and calls: "works" | Only half | Nobody sent the source again after them |
| Row 5: SEEK and MUTE go to the app in front | They do not | UISM did not deliver the wheel's SEEK to our app (`specs/00_common.md:69` [M]); CarPlay reads the wheel itself, only while its own music plays |
| Pressing the icon again, or HOLD, opens the grid; "Go to …" in both menus | Dropped | Nobody knows whether UISM reports such a press; the grid does it |
| Memory limits what can run | It does not | 2 GB in the car, over 800 MB free [M]; the emulator's 1 GB misled us |
| Sound first, then the screen | Resend, then the screen, then the sound | Steps 1 to 3 already give "Surround music with CarPlay directions", without the reserved files |
