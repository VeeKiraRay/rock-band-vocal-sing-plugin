# RB Vocal Sing

**A VST3 plugin for visualizing, testing, and editing Rock Band vocal charts inside REAPER.** It draws a scrolling note highway synced to the REAPER transport — so you can see how the chart will look in the game, sing into your mic to test that the notes and lyrics line up, and edit note pitches by dragging them right on the highway (or by editing in REAPER, with the highway following along live).

This is a **charting tool**, not a competition-grade scorer. The goal is to help you place notes and lyrics correctly — not to replicate the polished scoring engine inside Rock Band itself.

Built for Rock Band-style vocal authoring: it reads `PART VOCALS` (Solo) or `HARM1`/`HARM2`/`HARM3` (Harmonies) straight from your live REAPER project and follows your edits as you make them.

![Demo](assets/demo.gif)

---

## Requirements

- [REAPER](https://www.reaper.fm/) **5.x or later** (the primary, fully-featured host; tested on REAPER 7)
- A VST3-capable DAW if you want to run it elsewhere (degraded — see [Using inside REAPER vs other DAWs](#using-inside-reaper-vs-other-daws))
The plugin is VST3 only.

---

## Installation

1. Download the zip for your system (`...-Windows.zip`, `...-macOS.zip` or `...-Linux.zip`) from the [GitHub Releases](../../releases) page and unzip it. It contains `Rock Band Vocal Sing - Reaper.vst3`. (If no prebuilt release is available, or you want the latest, see [Building from source](#building-from-source).)
2. Copy `Rock Band Vocal Sing - Reaper.vst3` into your VST3 folder:
   - **Windows:** `C:\Program Files\Common Files\VST3`
   - **macOS:** `~/Library/Audio/Plug-Ins/VST3` (one build covers both Apple Silicon and Intel Macs). Delete any older copy first, because copying onto an existing bundle merges the two instead of replacing it.
   - **Linux (x86_64):** `~/.vst3`. Delete any older copy first, as on macOS. Make sure `~/.vst3` is listed in REAPER's VST plug-in paths. Built on Ubuntu 22.04, so it needs a distribution of that age or newer.
3. **macOS only:** the plugin is not signed by Apple, so macOS reports it as *"damaged and can't be opened"*. It is not damaged. Clear the download flag once, in Terminal:
   ```bash
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"Rock Band Vocal Sing - Reaper.vst3"
   ```
4. In REAPER: **Options → Preferences → Plug-ins → VST → Re-scan**, or just restart REAPER. If REAPER already tried to load the plugin before step 3, use **Clear cache and re-scan** instead.
5. Add **RB Vocal Sing** as an FX on a track (see [Setting up the plugin](#setting-up-the-plugin)).

---

## Quick start

1. Open the REAPER project whose vocal chart you want to work on. It should contain a `PART VOCALS` track (for Solo) or `HARM1`/`HARM2`/`HARM3` tracks (for Harmonies).
2. Add **RB Vocal Sing** to a track that is monitoring your microphone (see below). The plugin auto-detects the chart tracks by name — no file to load.
3. Enable **input monitoring** on that track (the speaker icon) so your mic audio reaches the plugin.
4. Press play. The highway scrolls, the chart notes drift past the playhead, and a white arrowhead shows the pitch you are singing.
5. Watch the traffic light in the stats panel: **green** when you are on the note, **yellow** when you are close, **red** when you are off.

The chart reloads automatically whenever you edit, undo, or change tempo in REAPER.

---

## Setting up the plugin

The plugin pitch-detects **whatever audio REAPER feeds into its input** — independent of which track holds the chart (that is read separately via the REAPER API). Where you place the plugin determines what it listens to.

### The primary use case: live mic monitoring

#### Step 1 — Tell REAPER which hardware mic to use

Open **Options → Preferences → Device** and set **Input device** to your microphone. This is a global setting — REAPER uses this device for all track inputs.

![Reaper preferences](assets/reaper_preferences.jpg)

#### Step 2 — Route that mic to the track

1. Create a **new, empty audio track**. The plugin pitch-detects everything on its track, so for pure mic input the track should have **no audio or MIDI items** on it.
2. Click the **input selector** in the track header (the small dropdown below the record-arm button) and choose **Input: Mono → Input 1**. This selects the first channel of the input device you set above — for a single USB mic that is the mic itself.

![Reaper track](assets/reaper_track.jpg)

#### Step 3 — Enable monitoring and add the plugin

3. Enable **input monitoring** on the track (the speaker icon). **Record-arm alone is not enough** — monitoring is what routes the mic audio into the plugin. Whether you are actually recording (⏺) makes no difference to pitch detection.
4. Add **RB Vocal Sing** to that track's FX chain.
5. In the plugin's **Settings**, tick **Live-mic used**. This tells the plugin your voice arrives late by the round trip out to your ears and back, so it lines your detected pitch up with the chart. Leave it off whenever the plugin is listening to playback instead (a stem or a recorded take) — that audio has made no such trip. It makes no difference until you set an **Output calib** value.
6. Press play and sing.

> **Tip — never record yourself by accident.** In the track's record-mode dropdown (next to the record-arm button) choose **Record: disable (input monitoring only)**. The track still feeds your mic to the plugin for pitch detection, but a global record will never capture your singing onto it.

### Other placements

| Where you put the plugin                          | What it pitch-detects                                                                                                                                                            |
| ------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| On a mic-monitored audio track                    | Your live voice (the primary case above).                                                                                                                                       |
| On a MIDI/synth track (e.g. with ReaSynth)        | Depends on FX order: **before** the synth → the track's audio input (mic, or silence if not monitoring); **after** the synth → the synth's audio output.                        |
| On an audio track with a recorded vocal take      | The recorded samples. Useful for offline review — play back a take and see how it matched the chart without singing live.                                                       |

**Stereo audio.** The plugin listens to both channels of a stereo track: their average, or one channel on its own when the other is silent (a take panned hard to one side, say). A mono stem or a microphone reads exactly as it would on one channel. **Stem readout**, **Analyse stem** and the [spectrogram](#spectrogram) hear a stereo stem the same way, so a played pass and an offline analysis of the same stem agree — with one exception: those three read the track's media items directly, so an effect placed *before* the plugin in the track's FX chain (an EQ, a pitch corrector) shapes what the plugin hears during playback but not what they analyse. The track's volume fader and pan reach neither.

---

## Using inside REAPER vs other DAWs

REAPER is the primary host. The plugin also loads in other VST3 DAWs, but the experience is degraded — there is no live REAPER API, so the chart cannot be read from the project or follow your edits. In that case it loads from a `.mid` file you pick instead.

|                          | Inside REAPER (primary)                                          | Other DAWs / standalone (fallback)                          |
| ------------------------ | --------------------------------------------------------------- | ----------------------------------------------------------- |
| Chart source             | Live project tracks, read automatically via the REAPER API      | A `.mid` file you pick with the **Load MIDI File** button   |
| Track selection          | Auto: `PART VOCALS` (Solo) or `HARM1`/`HARM2`/`HARM3` (Harmonies), by name | Same names, matched against track-name events in the `.mid` |
| Live edits               | Auto-reloads on any project change (edit, undo, tempo)          | Static — re-pick the file (or toggle Vocal Mode) to refresh |
| **Load MIDI File** button | Hidden (not needed)                                            | Shown                                                       |
| Transport time           | REAPER play / edit cursor                                       | Host playhead                                               |
| Mic pitch detection      | Identical                                                       | Identical                                                   |

In non-REAPER hosts, export your vocal tracks to a `.mid` file with the track names preserved, click **Load MIDI File**, and pick it. Switching Vocal Mode re-reads the same file.

---

## The interface

![Window overview](assets/overview.jpg)

From top to bottom:

| Area                    | What it shows                                                                                                                                                  |
| ----------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Top lyric strip**     | Harmonies only — the shared HARM2 + HARM3 lyrics above the highway.                                                                                            |
| **Note highway**        | The scrolling chart. Notes move right-to-left; the playhead is fixed at 30% from the left. A white arrowhead marks your live detected pitch.                   |
| **Bottom lyric strip**  | The Main (HARM1 / Solo) lyrics, below the highway.                                                                                                             |
| **Stats panel**         | The project time from REAPER's transport, your live pitch (note name, MIDI number, Hz), and the traffic light.                                                 |
| **Status bar**          | Faint diagnostics: `N fps \| REAPER priority: on/off \| renderer: CPU/GPU \| calib: out/in ms \| rate: 1.00 \| lead: N ms auto`. The fps figure counts frames actually drawn, and reads `--` when nothing needs drawing. **calib** is Output / Input calib from Settings. **rate** is REAPER's play rate (`[N/A]` where it cannot be changed from the plugin). **lead** (REAPER only) is how far REAPER processes audio ahead of what you hear: `auto` while **Compensate REAPER latency** corrects for it, `off` when it is only measured, `--` until something has played. |
| **Message bar**         | The chart status (e.g. "Loaded N notes from …"). Turns into an amber ⚠ warning if frames start dropping, and shows `Building spectrogram... N%` while a [spectrogram](#spectrogram) is being built. |
| **Control bar**         | Two rows in three columns: Vocal Mode over Lyric Mode; **Spectrogram** over **Actions** with the `<<` / `>>` seek buttons; **Settings** over **Detection** — see [Controls](#controls). |

### The note highway

- Notes scroll at the **Note Speed** rate (default 200 px/sec) with the playhead fixed at 30% from the left.
- In Harmonies mode, parts are colour-coded: **Main cyan**, **Harm2 amber**, **Harm3 brown**. Where a lower part sits on the same sustained pitch as a higher one, its bar is drawn thicker so the overlap stays visible.
- Lane grid lines mark every 2 semitones. The vertical range auto-fits the loaded notes (± 2 semitones of padding).
- The note names down the left edge are the lowest and highest lane by default; set **Pitch labels** to **Every lane** to name as many lanes as fit (on a tall range every 2nd, 3rd, 4th, 6th or 12th lane, always including the C's). **Lane shading** tints lanes in dark green so you can tell which note a lane is — **Piano keys** shades the sharps like a piano roll, **Every other lane** alternates so neighbouring notes such as C and C# always differ. Both are in [Settings](#settings-popup), and both help most with the [spectrogram](#spectrogram).
- **Note names use middle C = C3**, so the Rock Band vocal range (MIDI 36–84) reads **C1–C5**. This matches REAPER's MIDI editor, which is what you will be reading these against. Some other software uses scientific pitch notation, where middle C is C4 and the same range reads C2–C6 — if a tuner or a vocal-range chart names a note an octave above this plugin, that is why. The MIDI numbers are identical either way.
- The white arrowhead tracks your sung pitch at full (cents) precision, so slides and scoops glide smoothly. When you are within the **Pitch Tolerance** of an active note it locks onto that note's lane — steady green light, steady arrow.
- As you sing a note correctly, the sung portion of its bar **fills gold** (talkie columns get a faint gold wash on any voiced sound). The diagonal of a **slide** (the bend into a `+` note) fills gold too, wherever your pitch followed the slide's line within the Pitch Tolerance. Stop and scroll around — the gold stays so you can review how the take went, no matter how you move the cursor or what else you tweak in the project. It clears when the next pass starts (playing again after a stop or a seek; each lap of a repeat loop also starts clean); editing a note clears just that note's gold.
- A faint white **pitch trail** draws the contour you actually sang — raw pitch, no snapping — so scoops, drift and wobble are visible against the bars. It breaks across silences, follows the same clear-on-new-pass rule as the gold, and stays up while stopped: together they show *whether* each note was hit and *what* was sung. A stopped trail can also be kept for good — see [Saving a take as MIDI](#saving-a-take-as-midi).
- Each bar is labelled above it, according to the **Note markings** setting: the lyric, the pitch in brackets (`[D#4]`), both (the default), or nothing. Lyric labels are **Main-only** — HARM2/HARM3 lyrics live in the top strip — but pitch marks appear on every part, so you can read a harmony's interval straight off the screen.
- In Harmonies mode a harmony's marking is **dropped where there is no room** to draw it without covering the part above; the lead is never dropped. Parts one semitone apart are always too close to label both, and how much room two semitones gives depends on the chart's pitch range — so a marking may come and go along a phrase as the parts converge and separate. **Making the window taller is the lever** if you want more of them at once: it stretches the lanes apart, which is what decides whether two close parts can both be labelled.
- **Muted MIDI notes are not treated specially** — a note muted in the REAPER MIDI editor still draws and scores like any other. If you don't want a note charted, delete it or move it to another track. (Let us know if muting matters to your workflow — this can be revisited.)
- If no chart is loaded, the highway shows a diagnostic message (including the list of tracks it found, if the lead track is missing).

### Percussion notes

Charts can include **percussion** (tambourine, cowbell, hand clap) for the singer to play in vocal breaks. Playable percussion is MIDI note 96 on `PART VOCALS` (or `HARM1` in Harmonies mode); note 97, which only triggers the sound in game, is not shown — the game does not show it either.

- Each percussion note draws as a **ringed circle** across the middle of the highway, with a thin line marking its exact time.
- **Tap the mic** to play it. Any sound that opens the **Mic Gate** inside the note's window (about 100 ms either side of it, less where two notes are close together) counts — the same gate level that singing uses, so there is nothing extra to set up. It has to be a new sound: if you are still singing, or the gate is already open from background noise, there is no tap to detect.
- A hit **fills the circle gold**; a miss leaves it empty. Like the gold on sung notes, the result stays while stopped and clears when the next pass starts.
- The traffic light shows **GREAT** or **MISS** for each one (there is nothing in between for a tap), and grey while its window is still open.
- A circle drawn in **magenta** has singing too close to it — within its window, on any part. Official charts keep singing clear of percussion, and percussion under singing is reported to misbehave in game, so treat magenta as a hint to move one or the other. On the plugin's side it also means the tap will usually miss, because the singing is already holding the gate open.
- Percussion on `HARM2` or `HARM3` is ignored. No official chart puts it there and how the game treats it is undocumented.
- Percussion is not written by [Save take](#saving-a-take-as-midi) — that exports the sung pitch only.

### Traffic light

The stats panel compares your live pitch to the **closest active chart note of any part**, with cents precision (100 cents = one semitone). How forgiving it is comes from the **Pitch Tolerance** setting (default ± 50 cents):

| Light     | Meaning                                             |
| --------- | --------------------------------------------------- |
| 🟢 Green  | Within the tolerance of the note — you are on it.   |
| 🟡 Yellow | Within twice the tolerance — close.                 |
| 🔴 Red    | Further off than that.                              |
| ⚪ Grey   | No chart note active, or no pitch sung.             |

Between phrases the light also reports [percussion notes](#percussion-notes): green **GREAT** for a hit, red **MISS** for a miss.

> **About pitch detection.** The plugin uses the MPM (McLeod Pitch Method) algorithm at roughly 60 estimates per second, with a voicing gate that discards breath sounds, hard consonants and other unpitched audio, and a median filter that suppresses momentary octave errors on note attacks. It is a solid tracker but not infallible — if background noise still triggers spurious pitches, raise the **Mic Gate** in Settings, and if whole notes come out an octave low (common on AI-separated stems), see [Octave Guard](#octave-guard). The traffic light is a charting aid: consistent green across a phrase is a good sign that the notes and lyrics are placed correctly; don't treat individual flickers as a definitive grade.

### Octave Guard

Sometimes the detector lands the right note name in the wrong octave — usually an octave
**too low**. It shows up most on vocals separated out of a finished mix by an AI stem
splitter, whose artifacts make each cycle of the waveform slightly unlike the last.

**Octave Guard** (Settings, default **Off**) surfaces it. When it is on, the plugin also
watches for a competing pitch an octave above the one it reported, and marks the places
where that rival fits the sound almost as well:

| What you see                    | Meaning                                                                 |
| ------------------------------- | ----------------------------------------------------------------------- |
| Red arrowhead / red trail       | The detector is unsure which octave it heard, here.                     |
| `OCT? 88` in the stats panel    | Same, with the rival's strength as a percentage — 100 = a dead heat.    |
| Dim `oct 74` in the stats panel | A rival was noticed but rejected as too weak or too brief. Nothing else marks it; shown so you can see how close the calls are on your material. |
| Dim `oct --` in the stats panel | No competing octave was found here at all. |

**Read red as "not sure", not as "wrong".** A rival peak means the audio is genuinely
ambiguous about its period, and an octave error is only one reason for that. Two harmless
ones are common: a **pitch glide**, where the analysis window spans two notes at once, and
certain **vowels** whose tone colour puts more energy in the second harmonic than the
first. The guard ignores anything lasting under ~64 ms, which filters out most of both,
but the marks are still evidence rather than a verdict. Judge them in context: if the
notes around a red mark are all nearby in pitch, an octave jump there is unlikely and the
mark is a false alarm.

**If a wrong octave goes unmarked, tune the threshold to it.** The number in the chip and
the **Octave Threshold** setting are the same scale, so the adjustment is direct: park on
the note the plugin got wrong, read what the chip says (`oct 78`), and set the threshold
just below it (75). Everything at or above that strength is then marked.

Two things bound how far this goes. A `oct --` reading means no competing octave was found
at all, so the threshold is not the problem and lowering it changes nothing. And above
about **90 %** nothing is ever caught: the detector only picks the wrong octave in the
first place when the right one scored *below* its own internal bar, so a genuine error can
never show a number that high. The useful range is the low-60s to high-80s. Lower settings
catch more, at the cost of more false alarms — especially sustained ones on vibrato or on a
single vowel, which the guard's timing filter cannot remove.

The three modes:

- **Off** — the detector behaves exactly as it does without this feature.
- **Warn only** — marks doubtful spots; changes no pitch. Start here.
- **Warn + correct** — also moves those spots up an octave, in the readout, the traffic
  light, the pitch trail and any take you save. Only use it once **Warn only** has shown
  you the marks land where you would agree with them, since it rewrites pitches based on
  the same judgement.

It cannot detect the opposite error. A peak an octave *below* the reported pitch is
present for any periodic sound, so it carries no information — nothing can be inferred
from it, and the guard does not try.

### Lyric strips

Both strips honour the **Lyric Mode** toggle (Scrolling or Static) and share a gold / white / grey colour scheme. Scrolling mode slides the words along with the highway; Static mode lays them out on the current phrase's grid. If the text is too small (or too large) for your setup, the **Lyrics Size** setting scales both strips. On dense syllable runs, scrolling words can be packed tighter than their text is wide — the **Squash Guard** setting chooses how that overlap is resolved.

---

## Controls

The control bar along the bottom keeps only the things you reach for constantly; everything else lives in a **Settings** popup to keep the window uncluttered.

### Bottom control bar

Three columns, two rows: how the chart is presented on the left (Vocal Mode over Lyric Mode), the charting help in the middle (**Spectrogram** over **Actions**, with the `<<` / `>>` seek buttons either side of it), and settings on the right (**Settings** over **Detection**). Anything you set once rather than reach for constantly lives inside a popup.

| Control            | Row | Default   | What it does                                                                                                            |
| ------------------ | --- | --------- | --------------------------------------------------------------------------------------------------------------------- |
| **Vocal Mode**     | 1   | Solo      | Solo (`PART VOCALS`) or Harmonies (`HARM1`/`HARM2`/`HARM3`). Switching re-reads the chart; the window grows by one strip in Harmonies. |
| **Lyric Mode**     | 2   | Scrolling | Scrolling lyrics (move with the highway) or Static (laid out on the phrase grid).                                      |
| **Spectrogram**    | 1   | —         | Opens the heatmap popup — see [Spectrogram](#spectrogram). A **!** on the button means the heatmap is out of date or the chart notes are hidden. |
| **Actions**        | 2   | —         | Opens the take, stem and note-editing popup — see [Actions popup](#actions-popup).                                      |
| **`<<` / `>>`**    | 2   | —         | Jump the playhead back / forward 5 seconds (same as the Left / Right arrow keys).                                      |
| **Settings**       | 1   | —         | Opens the settings popup below.                                                                                        |
| **Detection**      | 2   | —         | Opens expert tuning for the pitch detector and Save take, off by default.                                               |

### Actions popup

The three steps of getting a take out of the plugin, in the order you use them, plus the note-editing switch. They share a popup because they are one workflow: read the stem, sweep it into a take, write the take out.

| Control            | What it does                                                                                                            |
| ------------------ | ----------------------------------------------------------------------------------------------------------------------- |
| **Stem readout**   | Read the vocal stem on this track instead of the mic while stopped — see [Reading the stem while stopped](#saving-a-take-as-midi). |
| **Whole stem**     | **Analyse stem** sweeps the entire stem offline into the pitch trail. Needs **Stem readout** on and the transport stopped; turns into **Cancel** with a running percentage while it works. |
| **Export**         | **Save take** writes the pitch trail to a new MIDI track. Enabled once you stop with a take on screen — sung or swept.  |

And, under **NOTE EDITING**:

| Control            | What it does                                                                                                            |
| ------------------ | ----------------------------------------------------------------------------------------------------------------------- |
| **Allow edits**    | Drag notes on the highway to change their pitch — see [Editing note pitches](#editing-note-pitches). Off, clicking the highway only moves the playhead. REAPER only. |
| **Pitches**        | **Align to audio...** moves the notes the spectrogram's chart check finds off to the pitch the audio shows, after a summary you confirm. Needs **Allow edits**, Solo mode and **Compare to audio** on a built spectrogram — see [Comparing the chart to the audio](#comparing-the-chart-to-the-audio). |

A sweep keeps running whether or not you leave the popup open, and its progress also shows in the message bar; reopen **Actions** to cancel it.

### Settings popup

Click **Settings** to open these. All of them are saved in the plugin's state, so they come back the way you left them next time.

| Control             | Default          | What it does                                                                                                                                                          |
| ------------------- | ---------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Frame cap**       | 60 fps           | Caps the render rate: 20 / 30 / 50 / 60 fps or Uncapped.                                                                                                             |
| **REAPER priority** | off              | When on, the plugin yields the shared UI thread so REAPER stays responsive under load: it skips frames when drawing takes too long, and stops pushing its redraws through while REAPER is busy. When off, it renders as fast as the Frame cap allows. **Leave it off for the smoothest playhead dragging** — see [Troubleshooting](#troubleshooting).      |
| **Smooth playhead** | off              | Estimates the playhead between audio blocks so the highway scrolls smoothly even with a large audio buffer. Lowering the block size is the better fix when you can — see [Troubleshooting](#troubleshooting). Only the picture moves smoothly: detected pitch still updates once per block, and scoring and saved takes are unaffected. While playing, the time readout drops its milliseconds (`02:34`); stopped, it always shows the exact position. |
| **Renderer**        | CPU (software)   | How the highway is drawn: **CPU (software)** (default), **OpenGL - session only** (GPU, reverts to CPU next load), or **OpenGL - persist** (GPU, remembered). The status bar shows `renderer: GPU` / `CPU`. OpenGL is experimental — see [Troubleshooting](#troubleshooting). |
| **Compensate REAPER latency** | on (off for sessions calibrated before it existed) | REAPER plays audio a little *after* it processes it — the audio buffer, plus up to a few hundred ms of **anticipative FX processing**. When on, the plugin measures that delay and shifts the highway by it, so notes cross the playhead when you hear them; the status bar shows it as `lead: 270 ms auto`. With it on, **Output calib** can usually stay at **0 ms**. REAPER only. |
| **Output calib**    | 0 ms             | Shifts **the chart** (−200…+500 ms, ±20 ms steps) to compensate for how late the song reaches your ears — your audio output latency. Positive = notes appear later, negative = earlier. Applies only while playing, so parking the edit cursor on a note start always puts that note exactly on the playhead line. The time readout and exported MIDI always use true project time. |
| **Input calib**     | 0 ms             | Shifts **your detected pitch** (−50…+250 ms, ±5 ms steps) to compensate for how late it is measured: your mic/interface input latency plus the analysis window. Raise this until the pitch trail sits on the notes — do **not** use Output calib for that, or the chart drifts off the song. |
| **Live-mic used**   | off              | Tick when singing into a mic: you sing to what you hear, so your voice is late by the output latency as well — **Output calib** gets added to **Input calib** for detection. Leave off when the plugin listens to playback: a vocal stem or a recorded take is already at its true project time and never made that trip. No effect at 0 ms Output calib. |
| **Note Speed**      | 200 px/s         | Scroll rate (100–400 px/s, 25 px steps). Higher = faster, notes more spread out; lower = slower, words pack tighter. Highway and lyrics always share this rate.      |
| **Note markings**   | Both             | What is written above each note on the highway: **Off**, **Lyric only** (what earlier versions drew), **Pitch only**, or **Both**. Lyrics are Main-only; the bracketed pitch (`[D#4]`) appears on every part. In Harmonies mode a harmony's marking is dropped where it would cover the part above — the lead is never dropped. |
| **Pitch labels**    | Ends only        | Note names down the left edge of the highway: **Ends only** (the lowest and highest lane) or **Every lane** — as many as fit, thinned to every 2nd, 3rd, 4th, 6th or 12th lane on a tall range, always including the C's. Each sits on a dark backing so it stays readable over notes and the spectrogram. |
| **Lane shading**    | Off              | Tints some lanes dark green so you can tell which note a lane is: **Piano keys** (the sharps, like the black keys of a piano roll) or **Every other lane** (alternating from C, so neighbouring notes always differ). Behind the notes, and on the [spectrogram](#spectrogram) only where the audio is quiet, so it never changes the colour of a heat line. |
| **Lyrics Size**     | 100 %            | Scales the lyric-strip text (50–200%, 10% steps). The strips — and the window — grow or shrink to match, so the highway keeps its height. Highway note labels are unaffected. |
| **Squash Guard**    | Off              | What scrolling lyrics do when packed words would overlap: **Spacing** pushes them apart (they glide back as room opens), **Auto-shrink** scales them down (to half size, then condenses), **Hybrid** shrinks a little (≤20%) and pushes the rest. Scrolling mode only — Static lays out whole phrases and never overlaps. |
| **Octave Wrapping** | on               | Wraps your detected pitch by octave to match the chart's range, so singing an octave too high or low still scores against the right note.                            |
| **Pitch Trail**     | on               | Draws the pitch you actually sang as a faint white contour on the highway (raw, no snapping), so scoops and drift are visible. Clears when the next pass starts.       |
| **Pitch Tolerance** | ± 50 cents       | How close to the note you must sing for a green light (± 25 / 50 / 75 / 100 cents; 100 cents = one semitone). Twice the tolerance still shows yellow. Lower = stricter. |
| **Octave Guard**    | Off              | Marks places where the detector is **unsure which octave** it heard — see [Octave Guard](#octave-guard) below. **Warn only** colours them red without changing anything; **Warn + correct** also moves them up an octave. |
| **Octave Threshold**| 80 %             | How strong the competing octave must be before the guard marks it (60–90%, 5% steps). Lower catches more and misfires more. Only used when Octave Guard is on. |
| **Mic Gate**        | —                | RMS threshold (0.001–0.05). Raise if background noise triggers false pitches; lower if quiet singing is ignored.                                                     |
| **Load MIDI File**  | —                | Only shown outside REAPER — pick the `.mid` chart to load.                                                                                                           |

The one setting that does **not** persist is **Renderer = OpenGL - session only**, which deliberately reverts to CPU on the next load (use **OpenGL - persist** if you want the GPU choice remembered).

---

## Moving around the song

The plugin can drive REAPER's transport so you can jump around without leaving the window. **Click the plugin once so it has keyboard focus**, then:

| Input                          | Action                                                                                          |
| ------------------------------ | ----------------------------------------------------------------------------------------------- |
| **Click anywhere on the highway** | Moves the playhead to the time you clicked. (When [edit mode](#editing-note-pitches) is on, clicking *on a note* drags its pitch instead — empty space still seeks.) |
| **Left / Right arrow**         | Jump the playhead back / forward 5 seconds (same as the `<<` / `>>` buttons).                    |
| **Up / Down arrow**            | Speed up / slow down playback — steps REAPER's play rate in 0.1× increments (0.1×–4×). Handy for learning fast passages slowly. |
| **H**                          | Hide / show the chart notes while the [spectrogram](#spectrogram) is shown.                    |
| **Shift + Left / Right**       | Jump to the previous / next note the chart check marks worth a look (Solo mode, with **Compare to audio** on) — see [Comparing the chart to the audio](#comparing-the-chart-to-the-audio). |

These all require REAPER (they drive the REAPER transport API) and have no effect in other hosts. Without keyboard focus the keys go to REAPER instead — for example **H** in REAPER's MIDI editor opens *Humanize notes*, which changes nothing unless you apply it.

---

## Editing note pitches

You can correct a note's pitch without leaving the plugin — REAPER only.

1. Open **Actions** and tick **Allow edits**, under NOTE EDITING. (It is greyed out if REAPER is not connected, or in a REAPER version without the write API.)
2. On the highway, **drag a note bar up or down**. The pitch snaps to whole semitones as you drag and the bar previews the new position live.
3. Release to commit. The change is written straight into REAPER's MIDI as a single undo step (labelled "Edit vocal note pitch"), so REAPER's Ctrl+Z reverts it.

With the spectrogram's **Compare to audio** on, the dragged note's strip is checked again as it moves — drag until it turns green. To move many notes at once, see **Align to audio** in [Comparing the chart to the audio](#comparing-the-chart-to-the-audio).

Only pitch can be changed this way (timing and lyrics are unchanged), and drags are clamped to the singable range so a note can never land on REAPER's reserved marker pitches. With **Allow edits** off, clicking the highway only moves the playhead — so you cannot nudge a note by accident while singing.

---

## Saving a take as MIDI

After singing a pass — or playing a recorded vocal through the plugin — you can keep the take: the **Save take** button in the **Actions** popup writes the pitch trail into your project as real MIDI notes. REAPER only.

1. Sing your pass, then **stop playback**. Stopping freezes the take (the trail and the gold stay on screen), and the button enables.
2. Open **Actions** and click **Save take**. A new track named `RB Vocal Sing <date> <time>` appears **directly below the plugin's track**, holding one MIDI item with the notes of your take. The message bar confirms with the note count and track name.
3. The whole export is a single undo step (labelled "Save RB vocal take as MIDI"), so REAPER's Ctrl+Z removes the track again.

What gets written follows the trail on screen, cleaned up for charting:

- Pitches snap to whole semitones, and vibrato or wobble around a note stays one note.
- Blips shorter than ~120 ms (detection spikes, hard consonants) are dropped, and brief unvoiced gaps inside a held note are bridged.
- Notes that would butt against each other get a small gap, so they read as separate notes in the MIDI editor.
- Times are true project time, whatever the calibrations are set to, so the notes line up with the source audio and the chart stays neutral about monitoring latency. Onsets still run slightly late against the waveform — roughly 5 ms starting a phrase and 30 ms on a mid-phrase syllable, because the detector needs enough of the new note inside its ~32 ms analysis window to identify it — so nudge the item left if you need frame-tight alignment. A take sung into a **mic** is later still, by your rig's own round-trip latency; a take read from a **stem** is not.

The button is greyed out while playing, when no take is on screen yet, outside REAPER, and in REAPER versions without the write API. Each save makes a fresh timestamped track — sing, save, tweak, sing again, and keep whichever take reads best.

**Reading the stem while stopped (Stem mode).** Open **Actions** and turn on **Stem readout**, and the pitch readout stops listening to your microphone and reads the vocal stem on the plugin's own track instead. Stop the transport, drag the edit cursor through the song, and the note name, Hz, traffic light, arrowhead and octave chip all describe the stem *at the cursor* — no playback, no singing. It is the quickest way to ask "what note is the singer actually on here", and with a chart loaded the arrowhead snaps to the charted note when the stem is within your Pitch Tolerance, so a wrong chart pitch shows up immediately.

Notes on the mode: it reads the track's **media items**, so it is unaffected by any FX on that track, and it needs a REAPER new enough to expose the audio-accessor API (the toggle stays greyed out otherwise). It only applies while **stopped** — during playback the stem reaches the plugin as ordinary audio and the normal path is already correct. Silence, or a gap between items, reads as silence rather than holding the previous note.

**Detection tuning (expert, off by default).** The **Detection** button (control bar, under **Settings**) opens tuning for the pitch detector — MPM, the McLeod Pitch Method, behind the arrowhead, the pitch trail, the gold, **Stem readout** and **Analyse stem** — and for how **Save take** cuts the trail into notes. It is meant for rough material — AI-separated stems, mostly, where letting a little too much through beats missing notes — and does not touch the spectrogram, which has its own settings. Everything in it sits behind one **Enable custom tuning** switch that starts off, and while it is off the plugin uses its standard, tested settings no matter what the sliders say. The sliders grey out to make that obvious. **Restore** puts them back to the shipped values and leaves the switch alone.

| Control | What it does |
| --- | --- |
| **Clarity Gate** (DETECTOR) | How clean a sound has to be before it counts as a sung note. Lower lets more through — breathy notes, consonants — at the cost of more false pitches. Raise it if a rough stem produces spikes between words. |
| **Min Note Length** (SAVE TAKE) | Shortest note **Save take** will keep. Lower it to catch fast syllables, raise it to drop detection blips. |
| **Gap Merge** (SAVE TAKE) | Gaps shorter than this inside a held note are bridged instead of splitting it. Raise it if consonants are breaking one word into several notes. |
| **Split Hysteresis** (SAVE TAKE) | How far the pitch must move before the export starts a new note. Lower splits more readily; raise it to keep vibrato as one note. |

The **Mic Gate** in Settings is deliberately not repeated here — it applies to every source whether custom tuning is on or off. And this panel is unrelated to **Live-mic used**: that one answers whether your input is a microphone and adjusts *timing*, nothing else.

**Analysing the whole stem at once (no playback).** With **Stem readout** on and the transport stopped, **Analyse stem** in the same popup reads the entire vocal stem on this track and fills the pitch trail from it in one pass — no playing, no singing. A progress percentage appears in the message bar and the button turns into **Cancel**; a four-minute stem takes a second or two. When it finishes, the trail on the highway is the singer's melody, the notes fill **gold** wherever it sits on them — scored exactly as playing the stem through would score them — and **Save take** writes the trail out as a reference MIDI exactly as it would a sung pass. With the spectrogram's **Compare to audio** on, the gold and the check's strip then read side by side across the whole song, with nothing played.

This is the fastest route to a draft chart: load the stem, then work straight down the **Actions** popup - Stem readout, Analyse stem, Save take - and refine the notes. The sweep stops at the song end (the `[end]` marker on an `EVENTS` track, or the last charted note) so a stray clip parked far down the timeline does not turn a four-minute stem into a twenty-minute scan. It replaces whatever take and gold were on screen, pressing play afterwards starts a new pass that replaces them in turn, and starting playback part-way through abandons it rather than mixing a half-analysed pass with a sung one.

**Charting from a stem:** put the plugin on a track with the real singer's vocal stem (see "Review takes offline" in [Tips](#tips)), play it through, stop, and save — the exported notes are a draft chart of the actual melody, ready to refine with [note edits](#editing-note-pitches). You do not need any notes on `PART VOCALS` first — with an empty chart the highway draws its axis, playhead and trail across the full singable range, so you can watch the take as it is captured. Leave **Live-mic used** off (the default) while doing this: the export is written at true project time either way, but with it ticked the trail is drawn — and the gold awarded — early against the notes by your Output calib value, so what you see while working would not match what you save.

---

## Spectrogram

The plugin can draw a **spectrogram** — a heatmap of the vocal audio, like REAPER's own spectrogram view — as the highway's background, lined up with the chart. It is there for four jobs:

- **Note length** — where a vowel starts and stops, against the bar charted for it.
- **Pitch** — each lane is one semitone, so a sung note's lowest bright line sits on its own lane. The lines above it are the same voice's overtones (12, 19 and 24 lanes up), not other notes.
- **Harmonies** — a second voice shows as a second stack of lines, and the gap between the two stacks is the interval.
- **Checking the chart** — **Compare to audio** marks every note with whether the audio has that pitch, and can align notes to it; see [Comparing the chart to the audio](#comparing-the-chart-to-the-audio).

REAPER only, and it needs a REAPER new enough to read track audio (the same as **Stem readout**).

![Spectrogram behind the highway](assets/spectrogram.jpg)

**Setting up.** Put the plugin on the track that holds the vocal stem. The spectrogram reads that track's **audio items** directly — not the live input, and not affected by any FX on the track — so it shows what is *ahead* of the playhead and works while stopped. A track with only MIDI items has no audio to show; the popup says so in amber. Drop an audio item onto it and the spectrogram starts building on its own.

**Turning it on.** Click **Spectrogram** (control bar, top of the middle column) and tick **Show spectrogram**.

- The part on screen is analysed first, then the rest of the song in the background. A thin bar along the top of the highway and a percentage in the message bar show the progress. A four-minute song takes a few seconds while stopped (just under 4 s on a desktop with the default **Combined** resolution, 2–3 s with the others), longer while playing. REAPER and the plugin both stay usable meanwhile.
- While it is shown, note bars draw see-through with an outline, and the gold on sung notes is see-through too, so the heat underneath stays visible.
- **Unticking it only hides it** — the analysis is kept, so showing it again is quick. It is **off again the next time the project is opened**, because it is rebuilt from the audio each session; the tuning settings below are saved.
- **Hide notes** under **CHART NOTES** (or the **H** key) hides the notes, their labels and percussion so you can look at the heatmap alone. It only does anything while the heatmap is shown. Scoring carries on, and notes cannot be dragged while hidden. An amber note in the highway corner and a **!** on the Spectrogram button remind you they are hidden. Like the switch above, it is not saved.

**When the audio changes.** Editing an audio item on the track — moving, trimming, splitting, a fade, item volume or pan — marks the spectrogram **out of date** rather than rebuilding it, because edits come in runs and rebuilding after each one would waste the effort. The old heatmap stays on screen, with an amber note in the highway corner, a **!** on the Spectrogram button and a message in the popup. When you are done editing, press **Regenerate** in the popup.

- Selecting items or tracks does not count, and neither do track volume, pan, mute or FX (the spectrogram reads the audio before them), nor edits on other tracks.
- **Undo keeps it out of date**, even when the undo puts back exactly the audio the heatmap was built from — press **Regenerate** to clear it. That is deliberate: rebuilding once is cheaper than trusting every way back to be detected.
- **Not detected:** replacing the audio file on disk outside REAPER (for example re-exporting a stem to the same file name). Press **Regenerate** after doing that.

**Tuning.** The **TUNING** section of the popup — saved with the project; **Restore** puts them all back.

| Control | Default | What it does |
| --- | --- | --- |
| **Resolution** | Combined | What the analysis favours. **Note timing**: crisp note starts and ends, blurred pitch. **Pitch & harmonies**: sharp pitch lines and close voices told apart, smeared starts and ends. **Balanced**: in between. **Combined**: runs both Note timing and Pitch & harmonies and keeps only what they agree on — sharp lines cut to their real length — at the cost of a slower build. Because it shows only what both agree on, a fast-moving or faint sound can come out patchy or faint; if a passage looks wrong in one mode, try another. On a slow computer, pick a faster mode before switching the spectrogram on. Changing it analyses the whole song again. |
| **Brightness** | +9 dB | Lifts or lowers the whole heatmap (−24 to +24 dB). Raise it for a quiet stem; lower it if everything glows. |
| **Contrast** | 50 % | Higher makes the voice's lines brighter and thinner and drops faint detail into the background; lower brings out faint detail, such as a quiet second voice, with dimmer lines and a busier background. |
| **Palette** | Heat | **Heat**: a black – red – yellow ramp. **Muted**: navy to pale violet, darker than the notes, trail and markers drawn over it. |
| **Pitch range** | Follow chart | How much of the pitch axis to show while the spectrogram is on. **Full range**: the whole vocal range, C1–C5, fixed — room for every voice and octave error. **Follow chart**: the highway's usual range, moving with the chart's range shifts. **Chart + 1 / + 2 octaves**: the same with half or a whole octave more above and below, for harmonies and overtones near the melody. Never re-analyses. |

**Reading it.** Set **Pitch labels** to **Every lane** and try a **Lane shading** in [Settings](#settings-popup) to see which note a line is on. With a vocal stem playing, the pitch trail landing on the bright lowest line is also a quick check that **Input calib** is right.


### Comparing the chart to the audio

**Compare to audio**, under **CHART NOTES** in the Spectrogram popup, marks each note with what the spectrogram holds at its pitch. It answers one question per note: *does the stem have a voice at this pitch during the note, and if not, where is the voice?* It is evidence from the audio — a second opinion beside the gold from the pitch detector — not a score, and not a verdict on the chart. It cannot tell which singer it heard, and it does not look for singing that has no note charted.

![Compare to audio strips and the cursor readout](assets/compare-to-audio.jpg)

It covers every part (Solo and Harmonies) over the whole song — ahead of the playhead and while stopped — as soon as the spectrogram has analysed that stretch. It applies only while the spectrogram is shown and, like the other switches there, is off again the next time the project is opened. A note dragged with [Allow edits](#editing-note-pitches) is checked again as it moves, so you can drag until its strip turns green.

**The strip.** Each note gets a strip along the bottom of its bar, on a dark backing so it reads over the heat, the bar and the gold:

| Colour | Means |
| --- | --- |
| Green | A voice sits on the note (within half a semitone). |
| Blue-green | A voice slightly off the note: half to three quarters of a semitone. Often a singer a little sharp or flat on a right note. |
| Red | The nearest voice is further off, up to 3 semitones. |
| Yellow | The voice is an octave above or below the note. The game scores any octave, so this is worth a look rather than a fix. |
| Black | Audio, but no voice anywhere near the note. |
| *(none)* | Silence, or not analysed yet. |

Talkies, slides (the gap before a `+` note) and percussion are not checked.

**The views** (the **Compare to audio** dropdown):

| View | What the strip shows |
| --- | --- |
| **Precision** | Every moment of the note, so scoops, vibrato and consonants show too. On notes that are right, around a fifth of the strip is typically not green. |
| **Soft start** | The same, but the first 50 ms of each note (a fifth of a short one), where a singer is still arriving on the pitch, takes the colour of what follows. |
| **Median** | One colour per note, from where its voice mostly sits, leaving out that same start. The quickest read of a whole song. |

Use the **Combined** (default) or **Pitch & harmonies** resolution: **Note timing** blurs pitch, so neighbouring semitones are hard to tell apart.

**The readout under the cursor.** While stopped, the message bar says what the check found for the note under the edit cursor, one entry per part:

| Readout | Means |
| --- | --- |
| `Main D4: aligned` | A voice sits on the note. |
| `Main D4: move up 1` | The voice is clearly off; this is the move **Align to audio** would make. |
| `Main D4: audio slightly below` | Slightly off. No move is suggested — judge it by ear. |
| `Main D4: audio above, no clear move` | Off, but no semitone reads nearer the voice — it sits between two. |
| `Main D4: audio an octave below` | The voice is an octave from the note. |
| `Harm2 B3: no voice near the note` | Audio, but no voice near this pitch. |
| `Main D4: no sound here` | Silence under the note. |
| `Main D4: aligned, then up 2 - bend?` | The end of the note (30 % of it or more) sits off in one direction: consider charting a bend — a `+` note — there. `down 1, then aligned - bend?` is the same at the start. |

In Solo mode it ends with a count of the notes worth a look: `[3/17 to check]` on one of them (its place in song order), `[17 to check]` anywhere else.

**Stepping to the notes to check** (Solo mode). **Shift+Right** / **Shift+Left** move the edit cursor to the next / previous note whose readout is not plain *aligned* — slightly off, a move, a bend, an octave, no voice or no sound — wrapping round at the ends. When none are left, the message bar says *All notes aligned, nothing to check*.

**Align to audio** (Solo mode). **Actions** → NOTE EDITING → **Align to audio...** (needs **Allow edits**) moves the notes the check finds off to the pitch the audio shows. Each move is checked where it lands — a note only moves if it reads nearer the voice there — so running it again moves nothing more. A panel opens first with what it found:

- how many notes are **clearly off** (0.75 semitones or more) and how many **slightly off** (0.50 to under 0.75);
- what it leaves alone: bends, octaves, no voice, no sound, and notes off with no clear move. Step to those with Shift+arrows and decide by ear;
- an amber warning when fewer than 30 % of the notes match the audio, which usually means the plugin is on the wrong audio track.

Choose **Align clear** (only the clearly-off notes), **Align all** (slightly off too) or **Cancel**. With nothing to move it still opens, as a report. The panel is not modal: the transport and the rest of the window keep working, and if a note changes while it is open the alignment is refused rather than applied to the wrong note. It also refuses while playing, while the spectrogram is out of date or still building, and in Harmonies mode. The whole alignment is one undo step in REAPER.

Treat the result as a starting point. It follows where the singer actually sat, which is not always where a chart should put the note — singers often sit between semitones, especially on short notes. To review it, duplicate **PART VOCALS** first and rename the copy (the plugin reads only a track named exactly `PART VOCALS`), align the original, then compare the two in REAPER's MIDI editor.

**What it cannot tell.**

- **Which singer it heard.** Checked against a lead-only stem, harmony parts read black (no voice), not red. Parts sung in unison share the same evidence, and parts an octave apart skip the octave test.
- **An overtone from a voice.** A note an octave and a fifth above the voice — its third overtone — can pass as green.
- **Fine timing.** The strip is only as sharp as the analysis, about ±30 ms with Combined, so very short notes are the least reliable.
- **The lowest notes.** Below about C2, neighbouring semitones blur together.
- **What a played pass hears.** Like the spectrogram, it reads the track's audio items before any track FX — see [Other placements](#other-placements).

---

## Tips

- **Monitoring, not record-arm.** The single most common setup mistake — enable the speaker (input monitor) icon on the plugin's track, or the plugin hears silence.
- **Calibrate once for your rig, in this order.** The two calibrations fix two different problems, and using the wrong one trades one misalignment for another.
  1. **Output calib** — does the chart line up with the song? Stop the transport, park REAPER's edit cursor exactly on a note start in the MIDI editor, and check the note sits on the playhead line (it will, since Output calib does not apply while stopped). Now play, and if the notes reach the line before or after you hear them, adjust until they match.
  2. **Input calib** — does your pitch trail line up with the chart? Sing a phrase you know you are hitting, and raise Input calib until the trail sits on the notes rather than trailing behind them. Tick **Live-mic used** so your output latency is counted here too.

  If you find yourself dragging **Output calib** negative to catch a late trail, that is the wrong knob — it drags the whole chart off the song. Use **Input calib**. Neither one moves the time readout or the MIDI that **Save take** writes.
- **Use Note Speed for readability.** If too many notes are crammed on screen, raise Note Speed to spread them out; if words scroll by too fast to read, lower it.
- **Slow down hard passages.** Press the Down arrow to drop REAPER's play rate (e.g. to 0.5×) and sing a tricky run at half speed; Up arrow brings it back. The highway and lyrics stay in sync at any rate.
- **Fix a wrong pitch on the spot.** Spot a note that should be a tone higher? Tick **Allow edits** in **Actions** and drag it — no need to switch to REAPER's MIDI editor. The bracketed pitch above the bar updates as you drag, so you can see exactly where it lands (leave **Note markings** on **Both** or **Pitch only** for that). Untick it again before you sing so you can't drag by accident.
- **Review takes offline.** Drop the plugin on a track that already has a recorded vocal item, then play it back — you get the same highway and traffic light without singing live. **Untick Live-mic used** (the default) so the recorded audio is placed at its own time: it made no round trip out to your ears, so applying your Calibration to it would draw the pitch trail early and make an accurate take look wrong. The Calibration value itself can stay where it is — the highway still lines up with what you hear, and so does the arrowhead: with a Calibration set, the plugin has already analysed a fraction of a second more audio than has reached your ears, so the contour stops at the playhead while playing and the last stretch appears when you stop.
- **Harmonies grows the window.** Switching to Harmonies adds the top lyric strip and widens the pitch range to span all three parts, so nothing clips off the top or bottom.
- **Keep it open while authoring.** Inside REAPER the chart reloads on every edit/undo/tempo change, so the highway always reflects the current state of your MIDI.

---

## Troubleshooting

**No notes on the highway / "No chart - capture only".**
Check that your project has a track named `PART VOCALS` (Solo) or `HARM1`/`HARM2`/`HARM3` (Harmonies) — matching is by the whole track name, ignoring case and spaces around it, so a copy named `PART VOCALS ref` or `HARM1 backup` is never read. The status bar lists the tracks the plugin found, which usually points to a naming mismatch. In a non-REAPER host, open **Settings** and click **Load MIDI File** to pick the chart. Note this is not an error state: with no chart the highway still draws its pitch axis, the playhead and your pitch trail across the full singable range, so you can capture a take and **Save take** it — see "Charting from a stem" above.

**No pitch is detected when I sing.**
Work through the setup in order: (1) check **Options → Preferences → Device** — your microphone must be selected as the **Input device** there; (2) check the track's input selector (the dropdown below the record-arm button) — it must be set to **Input: Mono → Input 1** (or whichever channel your mic is on), not "No input" or a MIDI input; (3) check that **input monitoring** (the speaker icon) is on — record-arm alone does not route audio into the plugin. You should see the track's level meters move when you speak before the plugin will detect anything. If detection is jumpy once it is working, raise the **Mic Gate**.

**REAPER is not picking up a microphone I connected after launching it.**
REAPER scans audio devices on startup and does not automatically detect hardware plugged in during a session. If you connected your mic after REAPER was already open, restart REAPER to pick it up.

**The traffic light never goes green even when I am on pitch.**
Your voice reaches the highway slightly after the notes. Raise **Input calib** until green lines up with being on the note, and tick **Live-mic used** so your output latency counts towards the same shift. Reach for **Output calib** only if the notes are also arriving at the wrong time against the *song* — that one moves the chart, so using it to chase a late voice pulls the whole chart off the music.

**Playing back a recorded take or a stem, the pitch trail sits before the notes.**
**Live-mic used** is ticked while the plugin is listening to playback. It adds your **Output calib** to the detected pitch, which is right for a voice (it arrives late by the round trip out to your ears and back) but wrong for playback, which is already at its true project time — so the trail and the gold land early by that amount. Untick **Live-mic used**; leave **Output calib** alone, since the highway still needs it to match what you hear, and leave **Input calib** alone too, since the analysis delay it compensates applies to a stem exactly as it does to a voice. The status bar shows which mode is active as `calib: +200/+30 ms live` / `calib: +200/+30 ms playback`. Saved takes are unaffected either way — they are always written at true project time.

**REAPER feels laggy or stops redrawing while the plugin is open.**
Enable **REAPER priority** so the plugin yields the shared UI thread, or lower the **Frame cap**, or make the plugin window smaller (paint cost scales with visible area). The message bar warns with an amber ⚠ **"Can't keep up"** when the plugin cannot render at the rate you asked for.

**The picture stutters while I drag REAPER's playhead (scrubbing).**
First check that **REAPER priority** is **off**. Dragging the playhead floods REAPER's UI thread, and Windows normally only hands the plugin its redraws once that thread goes quiet — which is why a fast drag used to leave the highway frozen. The plugin now pushes its own redraws through instead of waiting, *unless* REAPER priority is on: that setting exists to keep the host responsive, so it deliberately gives the time back.

If it still stutters with that off, switch **Renderer** to **OpenGL - session only**, which draws on its own thread and avoids the queue entirely. The message bar warns with an amber ⚠ **"Redraws are being starved"** when frames are genuinely going missing; that is a different fault from "Can't keep up" above and wants a different fix, which is why the two say different things.

Note that while the transport is stopped the highway follows the cursor at about 20 updates a second — that is how often the plugin asks REAPER where the playhead is, and it is the limit on scrub smoothness once everything above is in order.

**The fps number in the status bar reads `--`.**
Nothing is moving, so no frames are being asked for and any number there would describe nothing. Normal on a parked transport — it comes back as soon as the transport plays or you move the cursor.

**The fps number is lower than my Frame cap — 48 instead of 60, say.**
Your monitor's refresh rate is the real clock. The plugin can only draw when the display refreshes, so a frame always lasts a whole number of refreshes and the cap effectively rounds *down* to the nearest rate that fits.

On a 144 Hz monitor a 60 fps cap needs 2.4 refreshes per frame, which is impossible, so it takes 3 — and 144 ÷ 3 = **48 fps**. The same plugin on a 60 Hz monitor gives a clean 60. Nothing is wrong in either case; the number is simply honest about what reached the screen.

| Your monitor | Rates a cap can actually produce |
| --- | --- |
| 60 Hz | 60, 30, 20, 15 … |
| 144 Hz | 144, 72, 48, 36, 28.8 … |

If the missing frames bother you, either pick **Uncapped** (draws as fast as the plugin and REAPER allow) or choose a cap that divides your refresh rate evenly. Worth knowing that **50 fps on a 60 Hz monitor gives 30** for the same reason — if you want a middle setting there, 30 is the honest one.

The fps figure also counts only frames the plugin actually needed to draw, so it sits below the cap whenever nothing on screen changed. Amber warnings stay up for 5 seconds after the problem clears, so a warning that appears mid-drag can still be read once you stop dragging.

**The highway steps along at a low frame rate during playback, with no warning — or the message bar says "Highway limited to N fps by the audio buffer".**
Your audio buffer is large. While playing, the highway can only move when REAPER reports a new playback position, and REAPER does that once per audio block — so the block size caps the frame rate, however fast your computer is. At 48 kHz, 4096-sample blocks give about 12 frames a second, 1024 about 47, and 512 about 94. Nothing is broken, which is why the amber warnings stay silent; the plugin shows this as a separate blue-grey hint, with your block size in it, after a few seconds of playback at a rate well below what your Frame cap could otherwise deliver.

Lower the block (buffer) size in **Options → Preferences → Audio → Device**. On Linux, large defaults are common: the ALSA and JACK audio systems in REAPER let you set the block size directly. A smaller buffer also means less input delay for your mic, which helps the calibration too.

If you cannot lower it (a heavy project needs the large buffer, say), turn on **Smooth playhead** in Settings. It estimates the position between blocks, so the highway scrolls smoothly; the hint stops showing once it is on. Detected pitch still arrives once per block, so the arrowhead and pitch trail will still move in steps.

**The highway jumps back a little when I stop playback — or runs ahead of the song while playing.**
REAPER processes audio ahead of what you hear: by the audio buffer, and on tracks without live input monitoring by **anticipative FX processing** as well (measured at about 270 ms on a 128-sample buffer, 675 ms on 2048). During playback the plugin is handed the *processed* position; when you stop it switches to where the sound actually stopped, so an uncompensated picture steps back by that amount.

Turn on **Compensate REAPER latency** in Settings and set **Output calib** to about **0 ms**. The status bar's `lead` field shows the delay being compensated. Projects calibrated before this setting existed open with it off so they behave exactly as before — their Output calib was already absorbing this delay, and compensating twice would put the chart behind the song.

**OpenGL renderer flickers or behaves oddly.**
GPU rendering is experimental and host/driver-dependent. Set **Renderer** back to **CPU (software)** (the default) — that always works. If you want to try OpenGL without committing to it, use **OpenGL - session only**, which reverts to CPU on the next load; **OpenGL - persist** is the variant that remembers the GPU choice across sessions.

**The plugin is detecting a synth instead of my voice.**
On a MIDI/synth track, FX order matters — placed *after* the synth the plugin hears the synth output. Move it *before* the synth in the FX chain to hear the track's audio input instead.

**My singing is mixed with other audio in the detection.**
The plugin hears everything on its track. For a pure mic signal, put it on a **new, empty track** with no audio or MIDI items — any item on the track gets fed into pitch detection alongside your voice.

**The spectrogram is blank, or says "no audio items on this track".** It reads the audio items on the plugin's own track. Move the plugin to the track with the vocal stem, or put the stem on this one — it starts building on its own once audio arrives. A MIDI-only track has nothing to show.

**Compare to audio marks most notes red or black on a chart I trust.** Check the plugin is on the track holding that part's vocal stem — Align to audio's panel warns when under 30 % of notes match. A lead-only stem leaves harmony parts black, and a song charted an octave from the singer reads yellow, which the game does not mind. Rock vocals often sit between semitones, so some blue-green and red on short notes is normal.

**The spectrogram does not match the audio after an edit.** Press **Regenerate** at the bottom of the Spectrogram popup. Edits mark it out of date rather than rebuilding it, an undo keeps it marked, and replacing the audio file on disk outside REAPER is not detected at all — see [When the audio changes](#spectrogram).

---

## Building from source

```
cd rock-band-vocal-sing-plugin
cmake -B build
cmake --build build --config Release
```

Output: `build/RBVocalSing_artefacts/Release/VST3/Rock Band Vocal Sing - Reaper.vst3`

> **Build the Release config for actual use.** A Debug build (`--config Debug`) renders
> roughly **9× slower** — at large window sizes it can drop the highway to a stuttering
> frame rate that has nothing to do with your machine. Debug is for development and
> debugging only; if the plugin feels sluggish, first check you didn't install a Debug
> build.

JUCE 7.0.12 is fetched automatically via CPM. To install your build, copy `Rock Band Vocal Sing - Reaper.vst3` into your VST3 folder (`C:\Program Files\Common Files\VST3` on Windows) and re-scan in REAPER.

---

## License

The original source code of this project is licensed under the **MIT License** — see [LICENSE](LICENSE).

Note that the plugin is built with **JUCE** and the **Steinberg VST3 SDK**, which are dual-licensed under the **GPLv3** or a commercial license. Under the free/open-source path used here, a distributed binary (the compiled `.vst3`) links those frameworks and is therefore subject to the GPLv3. The MIT grant covers this project's own code, not the bundled third-party frameworks — see the third-party notice in [LICENSE](LICENSE) for details.
