# vocal-rb-sing — Project Reference

A JUCE 7 VST3 plugin that runs inside REAPER and helps author/test Rock Band vocal charts.
It reads mic input for pitch detection and displays a scrolling note highway synced to the
REAPER transport, letting the user sing along and see how well they match the chart.

**Status:** feature-complete PoC plus post-PoC features (Harmonies mode, Settings popup with
persisted settings, transport navigation, write-back note-pitch editing, save-take MIDI
export). Builds and runs inside REAPER. User-facing documentation lives in **README.md** (installation, setup,
usage) — keep it in sync when behaviour changes.

## Local working context

This file holds stable project knowledge only. Open work, the planned/completed-phase
document index, and other WIP notes live in **CLAUDE.local.md** (gitignored, not part of
a fresh clone) — check it before starting related tasks.

**Committed files must not cite gitignored paths.** `_upcoming/`, `_old/`, `_dev_tools/`
and `CLAUDE.local.md` do not exist in a fresh clone, so a comment pointing at
`_old/SOME_DOC.md §3` is a dead reference for anyone but the author. Keep the *substance*
in the committed file and name the effort instead of the file — "the 2026-07 code review,
1.4", not "CODE_REVIEW.md 1.4". Describing that a local-only area exists is fine where it
is explicitly labelled as such, as this section and the Dev tools section do.

---

## Host support (REAPER vs other DAWs)

Chart source is chosen automatically by whether REAPER's extension API was handed over
(`reaperApi.isLoaded()`). Both paths build the same chart data — only the source differs.

|                         | Inside REAPER (primary)                                              | Other DAWs (fallback)                                       |
| ----------------------- | -------------------------------------------------------------------- | ----------------------------------------------------------- |
| Chart source            | Live project tracks via the REAPER API (`readChartFromReaper`)       | A `.mid` file the user picks (`loadMidiFile`)               |
| Track selection         | Auto: PART VOCALS (Solo) or HARM1/2/3 (Harmonies), by track name     | Same names, matched against `.mid` track-name meta events   |
| Live edits              | Auto-reloads on any project change (edit/undo/tempo)                 | Static — re-pick the file (or toggle Vocal Mode) to refresh |
| "Load MIDI File" button | Hidden                                                               | Shown (in the Settings popup)                               |
| Transport time          | REAPER play/edit cursor (API)                                        | Host playhead via `getPlayHead()`                           |
| Mic pitch detection     | identical                                                            | identical                                                   |

The file-load path is **not dead code** — it is the genuine non-REAPER fallback and is kept
functionally in sync with the REAPER path (Solo + Harmonies, dedup, overlap thickness).
Open question pending user feedback: if nobody runs outside REAPER, the fallback (~130
lines + `juce_audio_formats`) could be deleted.

---

## File layout

```
rock-band-vocal-sing-plugin/          (repo root)
  CMakeLists.txt                  — JUCE 7.0.12 via CPM, VST3 only
  cmake/CPM.cmake                 — package manager
  README.md + assets/             — user-facing docs (screenshots, demo gif)
  CLAUDE.md                       — developer reference (this file)
  _upcoming/ + _old/              — planned / completed working docs (gitignored, local only)
  src/
    PluginProcessor.h             — RBVocalSingAudioProcessor decl + chart data types
    PluginProcessor.cpp           — lifecycle, processBlock, REAPER API handover,
                                    DEF_CLASS_IID (must stay in this one TU)
    PitchDetector.h               — rbpitch::Detector: the whole pitch-detection front end
                                    (conditioning, decimation, ring, detectors, median, hold)
                                    as an instance-owned type, so a second one can run
                                    offline without racing or sharing the live one's state
    PitchDetection.cpp            — rbpitch::Detector implementation + Autocorrelation/YIN/MPM
    ChartLoader.cpp               — readChartFromReaper / loadMidiFile / parseChartNotes +
                                    MIDI-text decode, pitch sections, harmony post-passes
    StemAudioReader.h / .cpp      — rbstem::AudioReader: RAII wrapper over one REAPER
                                    AudioAccessor, reading a track's item audio at any
                                    project time with no transport running
    TakeExport.h / .cpp           — rbtake::segmentPitchTrail: pure pitch-trail → MIDI-note
                                    segmentation (JUCE-free; unit-tested directly)
    HighwayRange.h                — rbhighway::visibleRange: pure pitch-axis rules (pad,
                                    clamp to the 36–84 vocal band, minimum span). Header-only,
                                    JUCE-free, unit-tested directly
    FrameHealth.h                 — rbperf::classifyFrames: pure frame-health rule (are the
                                    frames we ask for arriving, and if not, is it our paint
                                    or the host's message queue?). Header-only, JUCE-free,
                                    unit-tested
    NoteMarkings.h                — rbmark::placeMarkings: pure yield rule for the per-note
                                    highway labels (Main never yields; a lower part's label
                                    is dropped where it would cover a higher part's bar or
                                    label). Header-only, JUCE-free, unit-tested
    SlideHits.h                   — rbslide::hitInterval: pure slide-connector scoring (the
                                    gap between a note and its "+" note, against the straight
                                    line the diagonal draws). Header-only, JUCE-free,
                                    unit-tested
    PercussionHits.h              — rbperc::: pure vocal-percussion rules (hit windows with
                                    midpoint clipping, tap = gate edge, overlap-with-singing
                                    flag, fill progress, stats-light state, reload remap).
                                    Header-only, JUCE-free, unit-tested
    AudibleLead.h                 — rblead::LeadFilter: pure median filter for the measured
                                    lead of the drawn position over REAPER's audible
                                    GetPlayPosition() (render-ahead). Header-only, JUCE-free,
                                    unit-tested
    SmoothPlayhead.h              — rbsmooth::Estimator: pure Smooth-playhead rule (estimate
                                    the drawn position between audio blocks; never backwards,
                                    line fitted through recent reports, lead cap, seek snap).
                                    Header-only, JUCE-free,
                                    unit-tested
    TooltipBounds.h               — rbtip::tooltipBounds: pure tooltip placement (flip past
                                    each midpoint, then clamp). Header-only, JUCE-free,
                                    unit-tested; the box must never contain the cursor
    PluginEditor.h                — RBVocalSingAudioProcessorEditor decl
    PluginEditor.cpp              — editor lifecycle, VBlank frame loop, layout, paint dispatch,
                                    SettingsPanel popup, transport keys, note-pitch edit drag
    PluginEditorHighway.cpp       — drawHighway + drawStats + drawStatusBar + drawMessageBar
    PluginEditorLyrics.cpp        — drawLyricStrip (scrolling + static)
    EditorVisuals.h               — shared paint colours + lyric-suffix helpers (inline)
    reaper_api.h                  — IReaperHostApplication + typed ReaperApi struct
    extern/reaper_vst3_interfaces.h — Cockos interface (copied from JUCE examples)
  build/                          — cmake output (gitignored)
```

The processor and editor are each one class implemented across several `.cpp` files
(multi-TU split for readability). When adding a member function, put its body in the file
that owns that concern; declaration stays in the header.

---

## Input routing (pitch detection source)

The plugin pitch-detects whatever audio REAPER delivers into its input bus (channel 0 in
`processBlock`). The chart is read separately via the REAPER API — independent of which
track hosts the plugin. Key user-facing facts (full setup walkthrough is in README.md):

- Record arm is not enough — the track needs **input monitoring** for mic audio to reach
  `processBlock`.
- FX order matters on synth tracks (before synth = track input; after = synth output).
- On a track with recorded audio items, the plugin pitch-detects the rendered playback —
  useful for offline review of a recorded take.

---

## Architecture

### Threading model

| Thread                            | Does what                                                                                                                                                              |
| --------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Audio (`processBlock`)            | Pitch detection; writes `currentFrequency` / `currentMidiNote` / `currentPlaybackTime` atomics. `currentPlaybackTime` (from `getPlayHead()`) is the editor's playback hot path, not just a fallback. |
| Message (VBlank `onFrame`, paint) | All REAPER API calls (gated to ~20 Hz), chart loading, `cachedPlayTime`, repaint.                                                                                       |

REAPER API functions must **never** be called from `processBlock`.

### Key data flow

```
Reaper host
  └─ setIHostApplication()  →  reaperApi.load()    [one-time handover]

Editor onFrame() — VBlankAttachment, ≈ display refresh
  ├─ [≤20 Hz gate] GetProjectStateChangeCount()  →  if changed → readChartFromReaper()
  ├─ [≤20 Hz gate] GetPlayState()                →  playing vs stopped
  ├─ [≤20 Hz gate, stopped] GetCursorPosition()  →  cachedPlayTime
  ├─ [every frame, playing] currentPlaybackTime atomic → cachedPlayTime
  └─ repaint() (idle-gated)                      →  paint() reads cachedPlayTime + chartNotes
```

### REAPER API access

`PluginProcessor` holds a `ReaperApi` struct (`src/reaper_api.h`) of typed function
pointers loaded from `IReaperHostApplication::getReaperApi()`; the inner
`Vst3Ext : VST3ClientExtensions` overrides `setIHostApplication` to do the load.
`reaperApi.canEdit()` additionally checks the write-side pointers (note editing), and
`canExportTake()` the take-export set on top of that; `canAnalyzeOffline()` covers the
AudioAccessor set and is independent of the write side, since reading a stem needs no
write access at all. The processor also **retains the
host interface** (`reaperHost`, add-ref'd at handover, released in the destructor) so
the plugin's own `MediaTrack*` can be queried at point of use via `getReaperParent(1)`
— a handover-time capture comes back null because the FX isn't attached to its track
yet during instantiation (found 2026-07-20).

### Chart data

`std::vector<NoteInfo>` owned by `PluginProcessor`, **message-thread only**, sorted by
`startTime`. `NoteInfo`: start/end (seconds, absolute project time), pitch, lyric (UTF-8),
`isTalkie` (`#`/`^` suffix) / `isHidden` (`$` suffix) flags, `part`
(`Main`/`Harm2`/`Harm3`), `thickScale`, and a source back-reference
(`sourceTake`/`sourceNoteIndex`/`sourceTrack`/`sourceItem`, REAPER path only) used by the
note-pitch editor's `MIDI_SetNote` write-back.

- Lyrics: MIDI text events of **type 1 or type 5** matched to the nearest note-on within
  50 ms. Both types are required — type 5 is the MIDI "lyric" event this project's own
  charts use, while real RB exports (RBN/Magma convention) write lyrics as type-1 "text"
  events; accepting only type 5 loaded imported charts with every note and no lyrics.
  Because animation/venue cues (`[idle]`, `[mellow]`, `[play]`) share those event types,
  **bracketed text is skipped** (`isBracketedMarkerText` in `LyricText.h`) — the bracket is
  the only thing separating a cue from a lyric. The talkie/hidden flags classify the
  lyric's whole trailing suffix run (`LyricText.h`), so `"word#$"` is both.
- Marker pitches (named constants in `PluginProcessor.h`): `kRangeShiftPitch` 0 =
  Range Shift section boundary, `kPhraseMarkerPitch` 105 = phrase, `kOverdrivePitch`
  116 = overdrive, `kPercussionPitch` 96 = playable percussion (collected into
  `chartPercussion`), ≥ `kFirstReservedPitch` 96 = reserved (all excluded from `chartNotes`).
  `kPercussionSamplePitch` 97 (sample-only percussion) is dropped like any reserved pitch;
  it is named only so the pairing with 96 is visible.
  `kLyricShiftPitch` 1 = RB3 lyric shift is filtered too, but unlike the others it is
  *dropped* rather than collected — nothing consumes it yet. It has a named constant anyway
  because charting it dragged the highway floor down to MIDI 0 (found in the 2026-08 chart
  review), and because the pitch-edit drag floor is expressed as `kLyricShiftPitch + 1`.
  Stated as a MIDI number on purpose: an octave *name* here would go stale the moment the
  display convention below changed, and it did.
- **Octave numbering: middle C is C3** (`kOctaveOfMidiZero` = −2 in `EditorVisuals.h`), so
  the vocal band 36–84 reads **C1–C5**. Every note name in the plugin — pitch axis, note
  markings, stats band — is formatted by `noteNameFor`, so this is one constant. It is the
  Yamaha/Roland convention; the plugin shipped for a while on scientific pitch notation
  (middle C = C4, band C2–C6) and named every note an octave high. Nothing caught it until
  the pitch was drawn on the bars, because an off-by-one octave is invisible without a
  reference beside it — which is what `NoteNamingTests.cpp` now is. Deliberately not a
  setting: there is one DAW beside this plugin and it shows one convention.
- Pitch range (`chartMinPitch`/`chartMaxPitch`) = loaded note min/max ± 2 semitones,
  clamped into the singable band (`rbhighway::kVocalLow/High` = 36–84). This pair is the
  **octave-wrap scoring range only** — the highway draws the section min/max through
  `rbhighway::visibleRange` instead, so changing these numbers moves scoring, not the
  picture. The minimum-span rule is deliberately not applied here (widening the wrap range
  would send a sung pitch to a different octave than the one drawn).
- `songEndTime` from an `[end]` text event on an EVENTS track, else the latest note end.
- Muted MIDI notes are **deliberately not treated specially** — they draw and score like
  any other note (CODE_REVIEW 1.8 decision, 2026-07-17: not a common Rock Band authoring
  case; revisit if a user asks — options were skip, or render dimmed). Documented in README.
- Both loaders share `clearChart()` + `finalizeChart()` (`ChartLoader.cpp`) for
  everything after "find source + parse" — the REAPER/file paths stay in sync structurally.
- `finalizeChart()` also fills the per-note render cache (`displayLyric`,
  `syllable`/`glue`, `effectiveEnd` = end of the same-part raw-`"+"` chain) and the 12
  pitch-class octave-wrap candidate lists, and bumps `chartVersion` — the editor's
  lyric-width and phrase-layout caches key off `getChartVersion()` for invalidation
  (2026-07 PERF series). Paint never allocates strings or rescans the note list.

### Vocal mode (Solo / Harmonies)

`vocalMode` atomic on the processor; the editor's Vocal Mode buttons set it and call
`reloadChart()` (re-reads REAPER if connected, else the remembered `lastMidiFile`).

- **Solo:** first track containing `PART VOCALS`, all notes `Main`.
- **Harmonies:** `HARM1`/`HARM2`/`HARM3` combined into one list. Range Shift sections come
  from HARM1 only; phrase markers are collected per part (HARM1 → `chartPhrases`,
  HARM2 → `chartHarm2Phrases`, HARM3 → none).
- Post-passes (both in `ChartLoader.cpp`): `applyHarmonyOverlapThickness` — a lower part
  in sustained unison with a higher-priority part gets a thicker bar (Harm2 ×1.3,
  Harm3 ×1.6); `dedupHarmonyLyrics` — a HARM3 lyric duplicating HARM2's within 30 ms is
  marked `isHidden`.

---

## Implemented features (summary)

Details live in the code; this is the map of what exists and its non-obvious decisions.

- **Pitch detection** (`rbpitch::Detector` in `PitchDetector.h`/`PitchDetection.cpp` +
  `NsdfPeak.cpp`; `processBlock` owns only publishing): MPM fixed as the algorithm (processor default `pitchMethod = 2`;
  Autocorrelation and YIN remain code-level fallbacks). Pipeline: high-pass at the
  band floor + 2× 6 kHz low-pass → integer decimation to a fixed **~24 kHz** internal
  rate (`detectRate` — all window/lag maths is host-rate-independent by construction,
  so high sample rates need no buffer scaling) → 768-sample window (~32 ms) analysed
  every 256-sample hop (**~94 estimates/s**) → RMS gate (`gateThreshold`) → FFT NSDF
  (`juce::dsp::FFT`, 2048-point) → `rbpitch::findNsdfPeak` (zero-lag-lobe skip, key
  maximum, boundary-lag rejection, clarity gate at NSDF peak < 0.80 = unvoiced,
  parabolic interpolation) → 3-tap median → 24-hop (~260 ms) hold decay.
  - Each `HopSample` is timestamped at its window's **centre**, not at the sample that
    triggered it — see the 2026-08-08 backlog entry in CLAUDE.local.md for the measured
    latency figures and for the mid-phrase asymmetry that timestamping deliberately does
    *not* correct.
  - The searched band is **60–1200 Hz** (`rbpitch::kMinFreqHz`/`kMaxFreqHz`), sized
    around the RB vocal range MIDI 36–84 with ~6% headroom — boundary rejection
    discards a peak landing *on* a bound, so a tight bound rejects real content.
  - `NsdfPeak.h/.cpp` is pure and JUCE-free so the peak-picking decisions are unit
    tested on hand-built NSDF tables (`tests/NsdfPeakTests.cpp`), including hidden
    `[.sweep]` accuracy sweeps across analysis rates and window lengths.
  - **Octave guard** (`octaveGuard` 0=Off 1=Warn 2=Warn+Correct, default Off): when on,
    `findNsdfPeak` additionally looks for a peak near `bestTau / 2` (±6% window, required
    to sit inside the walked region and to be a genuine local maximum, parabolically
    interpolated like the main peak) and reports `octaveRatio` / `octaveTau`. A rival at
    or above the `octaveThreshold` setting (default `kOctaveRivalRatio` 0.80, user-tunable
    0.60–0.90) that persists `kOctaveRunHops` (6) consecutive
    voiced hops is believed; in Correct mode `detectPitchMPM` then returns the rival lag,
    **before** the median filter, so scoring, the trail and the take export all agree.
    Off passes `octaveRivalRatio = 0`, which skips the search — the detector is then
    bit-for-bit its pre-guard self. Rationale and the false-positive findings come from
    the 2026-08 octave-guard work.
  - Design rationale: the 2026-07 engine-v2 phase (original v2) and the 2026-08
    detection-range findings (range fix + 24 kHz move), which hold the measurements
    behind both.
- **Chart loading**: REAPER path (auto-reload on `GetProjectStateChangeCount` change) and
  `.mid` fallback, per the host-support table above.
- **Highway** (`drawHighway`): horizontal scroll (`pixPerSec`, default 200 px/s), playhead
  at 30 % from left, per-part z-order Harm3 → Harm2 → Main (Main cyan / Harm2 amber /
  Harm3 brown), `+`-lyric bend connectors, talkie notes as translucent columns,
  **note markings** (see below), Range-Shift section boundaries with direction arrows, phrase
  separator lines, white (or amber-when-octave-wrapped) live-pitch arrowhead — drawn at
  the fractional pitch (glides, no semitone stepping) and snapped onto the closest
  active note's lane when within the Pitch Tolerance (b2 visual snap; the idle-repaint
  gate tracks `currentMidiFloat` so sub-semitone movement repaints, and the heard sample's
  `octaveRatio` for the same reason — doubt moves independently of pitch), octave-guard
  doubt marking when the guard is on (`kOctaveDoubtColour` red arrowhead — outranking the
  octave-wrapped amber — plus red trail segments built as a second `juce::Path` in the
  same walk, sharing the boundary vertex so the contour stays unbroken; the stats chip
  shows `OCT? nn` confirmed / dim `oct nn` for a rival seen but not believed, in a column
  taken only while the guard is on so Off keeps the pre-feature layout), and note-hit
  highlighting — `updateNoteHits()` (called from `onFrame()`) accumulates per-note
  sung-within-tolerance spans (`noteHitSpans`; accumulation only while actually
  playing on the REAPER path, since the stopped-state time follows the edit cursor;
  persist while stopped for review, cleared when the next pass starts via
  `hitResetPending` — armed by any time discontinuity *and* by every stopped→playing
  transition so the reset is independent of REAPER's cursor-on-stop preference,
  fired on the next accumulating frame; while playing the gold is clipped at the
  playhead line, since in playback mode the scoring window runs a calibration ahead of
  the listener's ears and a note would otherwise light up while still approaching the
  line (inert with a live mic, lifted when stopped — same rule as the trail);
  chart reloads remap spans by note identity
  via `remapNoteHitSpans()` — tolerance-matched, since REAPER take rewrites drift
  the PPQ→time recompute by ULPs, and robust to transient empty reads — so only
  actually-edited notes lose their gold) and the
  note loop fills them gold (`kNoteHitColour`; a white overlay was too faint on
  cyan — see EditorVisuals.h) (the slide diagonal before a `+` note scores and fills
  gold too: no MIDI note covers that gap, so `rebuildSlides()` lists the gaps with the draw
  loop's predecessor rule and `rbslide::hitInterval` (`SlideHits.h`) scores each hop interval
  exactly against the line from the previous pitch to the `+` pitch, with the tolerance
  widened by `|slope| × kDetectLagSec` (20 ms, capped at `kMaxLagAllowanceSt` 0.8 st: the
  legato detection lag on a steep slide exceeds the whole tolerance even for a flawless
  glide, but 30 ms uncapped proved too generous on a real song; past ~40 st/s the charter
  should ease the slide rather than the scoring), into `slideHitSpans` -
  same lifecycle as `noteHitSpans`, but its remap also requires the predecessor unchanged,
  since editing it moves the line) (b3; the coverage ratio is the future phrase-scoring
  input), and a pitch trail (b4) — `updateNoteHits()` also appends the sung
  fractional pitch per frame (`pitchTrail`, gap markers break silences, same
  new-pass lifecycle as the hit spans) and drawHighway strokes it as a faint white
  contour (`kPitchTrailColour`) behind the arrowhead, raw/unsnapped, octave-wrapped
  per-sample at draw. Trail samples are stored on the raw project timeline and shifted by
  `detectionOffsetSec()` at draw (see the three-timelines gotcha); while playing the
  contour stops at the sample being heard (`heardDetection()`), so it never runs ahead of
  the arrowhead — the clip lifts on stop, since a cursor snap-back would otherwise hide the
  whole pass. Pitch range
  animates per Range-Shift section (smoothstep over the marker length); the per-frame
  geometry is cached (`lastHighwayArea`/`lastFMinP`/…) so mouse hit-testing matches the
  screen exactly. The per-section target range comes from `rbhighway::visibleRange`
  (`HighwayRange.h`) — pad ± 5, clamp into 36–84, minimum 12-semitone span. **Chart-less
  capture:** an empty note list no longer returns early — the axis falls back to the whole
  singable band (`kVocalLow/High`), octave wrapping is forced off (nothing to wrap onto, and
  the candidate pool is empty), and the old full-area "no notes" banner is demoted to a
  corner hint, so a reference pass against a stem is visible while it is captured. Every
  note-driven loop is already inert on an empty list, so nothing else needed gating; the
  trail and Save take never had a chart-state gate at all.
- **Note markings** (`noteMarkings` setting: Off / Lyric only / Pitch only / Both, default
  **Both**): what the highway writes above each bar. The lyric half is the inline label the
  highway always had — Main only, since HARM2/HARM3 lyrics live in the top strip. The pitch
  half (`[D#4]`, `pitchMarkFor` in `EditorVisuals.h`) applies to **every part**, because the
  reason harmony lyrics are excluded does not apply to a pitch and reading the interval off
  the screen is the point of Harmonies mode. Both halves share **one** label above the bar
  rather than one above and one below: two rows per note doubles the ink, and the space under
  a bar is exactly where the next harmony bar sits. The pitch is always bracketed — a lyric
  can be a bare note letter (`A`, `Be`), so an unbracketed pitch beside one is ambiguous.
  Talkies get no pitch mark (spoken, and their bar is a full-height column, not a lane);
  `"+"` bend notes do, since a slide's pitch steps are the thing worth reading.
  - **Placement** is a collect → place → draw pass over `markScratch` (the squash guard's
    `pillScratch` pattern), because bars run Main-*last* for z-order while labels must be
    placed Main-*first*, and because a label has to see bars of parts not yet drawn. The rule
    itself is `rbmark::placeMarkings` (`NoteMarkings.h`, pure + unit-tested): Main is accepted
    unconditionally, anything else only when its label clears every accepted label and every
    higher-priority *bar*. Testing labels against labels alone is not enough — since a label
    sits above its own bar, what a lower part usually runs into is the bar above it.
  - The clearance is **geometry, not a semitone count**: a label wants 12 px above its own
    bar, and the gap between two bars `k` semitones apart is `(k-1) × noteH + 1`. So a
    harmony one semitone under Main can never be labelled at any lane height, while two
    semitones apart depends on the chart's pitch range. `NoteMarkingsTests.cpp` pins both.
  - Widths come from `hwLabelWidthCache` (chartVersion + font-height keyed, the strip cache's
    twin at the highway's fixed 10 pt) and a 128-entry pitch-mark width table, so paint
    neither allocates a string nor re-measures.
  - Deferring labels to after every bar is the **one** way `Lyric only` differs from the
    pre-feature build: a label overrunning a short bar now reads over the next Main bar
    instead of under it.
- **Percussion notes** (`chartPercussion`, `rbperc::` in `PercussionHits.h`): pitch 96 from
  PART VOCALS (Solo) or HARM1 (Harmonies). **HARM2/HARM3 percussion is skipped** — official
  charts never use it and the game's behaviour there is undocumented. `finalizeChart` runs
  `rbperc::prepare` (sort, fold duplicates, assign windows) then `markOverlaps`.
  - **The MIDI length is ignored.** Charts write it as an arbitrary stub (mostly 32nds and
    16ths, up to a quarter), so the hit window is a fixed ±100 ms around the start (briefly ±200 while taps were being
    lost to the stale-hop skip below; with that fixed, ±100 hits reliably),
    **clipped at the midpoint** between neighbours — official charts space percussion as
    tightly as ~137 ms, so the windows really do collide and one tap must not score two.
  - **A hit is the gate's closed→open edge inside the window**, read off `HopSample::voiced`,
    which is the raw RMS gate (`aboveGate`), not "pitch found" — an unpitched tap registers
    with no detector change, and the raw gate has no hold decay. The edge, not "open
    anywhere in the window", so a sung tail or a noise floor above the gate cannot score.
    Scored in `updateNoteHits()` on the detection timeline, in the same hop walk as the
    spans and trail (see the hop-timeline gotcha). Misses are resolved `kResolveLagSec`
    (150 ms) after the window closes, because hops reach the editor well after the frame
    whose time they fall in; `percResolvedUpTo` keeps a seek from calling the notes it
    jumped over missed. `percHits` shares
    the note-hit lifecycle — playing only, kept while stopped, `hitResetPending`, remapped
    by start time on reload (`rbperc::remapByStart`), parked across an empty read.
  - **Overlap warning:** a window intersecting any sung note of any loaded part (talkies
    included) draws magenta (`kPercOverlapColour`). Official charts never put singing
    within 200 ms of percussion, so it is silent on them; it exists because percussion
    under harmony singing is reported to misbehave in game. Such a tap also usually misses
    here, since the singing already holds the gate open — consistent with the hint.
  - **Drawing:** ringed grey-cored circle at the highway's vertical centre plus a timing
    line, drawn *over* the bars. The gold fill grows over `kGrowSec` keyed on **drawing**
    time against the hit's detection time, so in playback mode it starts as the playhead
    reaches the tap, and it is full while stopped. That keying is why no idle-repaint gate
    input was needed: it only animates while playing, when the play time already repaints
    every frame.
  - **Stats light:** only when no sung note is active — GREAT / MISS (the vocal labels; a
    tap has no in-between), `---` while the window is open, result held `kLingerSec` after
    the window. A miss is not shown before the drawn window closes, since scoring can
    resolve it a calibration earlier.
  - Not exported by Save take and not touched by the stem tools.
- **Stats panel** (`drawStats`): time `MM:SS.ms / end`, live note name + MIDI + Hz,
  traffic light vs the closest active note of any part, scored in cents from
  `currentMidiFloat` (within ±`pitchTolCents` = GREAT, within 2× = CLOSE, else MISS;
  talkie = presence detection; silence during an active note = MISS). Octave wrapping
  wraps the rounded note and carries the sub-semitone offset across.
- **Lyric strips** (`drawLyricStrip`): bottom = Main, top = HARM2+HARM3 (Harmonies only).
  Scrolling mode (word pills, sub-pixel GlyphArrangement positioning) or Static mode
  (current phrase + dim next-phrase preview; bottom strip uses HARM1's phrase grid, top
  uses HARM2's). The Lyrics Size setting (`lyricScale`, 50–200%) scales strip text,
  pill metrics and the strip heights — strip/window heights are computed
  (`lyricStripH()`/`windowH()`/`windowHHarm()` in PluginEditor.h replaced the old
  `kLyricH`/`kWindowH`/`kWindowHHarm` constexprs); fonts are rebuilt lazily on scale
  change and the lyric-width cache keys on font height. At 100% rendering is identical
  to pre-feature. **Squash guard** (`squashGuard`, `SquashMode` enum, default Off)
  de-overlaps dense scrolling pills: the scrolling branch is collect → adjust → draw
  passes over a persistent scratch vector (`pillScratch`); Spacing = greedy push-right
  (continuous in t, pills glide back onto their anchors), Auto-shrink = proportional
  glyph scaling via AffineTransform (floor 0.5, then fitted-squash to 0.25 + ellipsis;
  no per-frame Font construction), Hybrid = cap at 0.8×width then push the rest. Off
  renders byte-identically to pre-feature (2026-07 squash-guard work).
- **Status + message bars**: `fps | REAPER priority | renderer | calib | rate | lead` diagnostics
  (`lead`, REAPER path only: how far the drawn position runs ahead of REAPER's audible
  `GetPlayPosition()` while playing, median-filtered on the poll; suffixed `auto` when
  compensated, `off` when only measured - see the calibration gotcha)
  (the calib field reads `out/in ms`, appending ` live` / ` playback` when the *output*
  offset is non-zero — at 0 ms the mode cannot change anything, so it is left off — and
  ` (stopped)`, since the output offset is not applied while stopped); chart status string,
  overridden by an amber frame warning, itself overridden by the take-export flash.
  The **fps field is measured, not modelled** (2026-08-29): three counters — `onFrame`
  entries before the throttle, `repaint()` calls the idle gate approved, and `paint()` calls
  — differentiated over a ~1 s window and classified by `rbperf::classifyFrames`
  (`FrameHealth.h`, pure + unit-tested) into Healthy / PaintTooSlow / Starved.
  The field shows **delivered frames only**, and `--` when nothing is asking
  for frames — a parked transport left the last busy second's number on screen, which reads
  as a fault that isn't there. The full `drawn/wanted/ticks` triple is **`RB_PAINT_PROFILE`-
  only**: it is the diagnosis, not a user-facing number, and the flag is the right home
  because frame timing has to be measured in *Release* (lesson 7), which a Debug guard would
  prevent. Each
  verdict prints **different advice**: the two starved states share a remedy (OpenGL) but not
  a sentence, because in the thread-starved case requested and delivered agree perfectly and
  "N of M drawn" would say "4 of 4". `achievableFps` stays modelled on purpose — "what could
  we manage" is not observable by counting, and PaintTooSlow quotes it.
  The warning is **held for `kFrameWarnHoldSec` (5 s) after the fault clears**, re-armed on
  every bad window, with the figures latched at arming time: these faults are bursty (a
  playhead drag ends the moment the user pauses to read) and the live numbers have recovered
  by the time the held message is read, so an unlatched message would contradict itself.
  `frameWarnActive` is a paint input for the same reason `flashActive` is — the hold exists
  to be read after the fault clears, which is exactly when nothing else repaints.
  **Large-buffer hint** (2026-11-12): a separate, calmer message ranked below the frame
  warning. While playing the picture can only move when the reported position does, and
  that happens once per audio block, so a big buffer caps the frame rate (4096 @ 48 kHz =
  ~12 fps) while `classifyFrames` correctly sees every requested frame delivered. The
  editor counts position changes per tick (before the throttle, REAPER path, only windows
  that played throughout) and `rbperf::positionLimited` compares them with
  `rbperf::deliverableFps` — the cap after refresh quantisation, with the tick rate as the
  refresh. Three bad windows in a row (`BufferLimitStreak`) arm it, held and latched like
  the warning. **Measured, never computed from the block size**: the size a host passes is
  a maximum and REAPER's anticipative FX can deliver blocks in bursts; `lastBlockSize` is
  only quoted as the thing to change. Profile builds append the rate as a fourth figure,
  `drawn/wanted/ticks/pos`.
- **Controls**: bottom bar, **two rows of three** — row 1 (Vocal Mode, Lyric Mode,
  `<<`/Settings/`>>`), row 2 (Actions, Advanced), each row-2 button `kBtnW` wide and
  centred in its third so both sit on a column row 1 established. Three design rules hold
  it together: **row 2 carries only popups** — two iterations put working controls there
  and both failed the same way, first as a false Allow-edits/Save-take pairing, then as a
  lone toggle-styled Allow edits button that read as half of a broken segmented pair next
  to the real Solo/Harmonies and Scrolling/Static pairs; **the left third stays empty**
  rather than take a wrong occupant; and **Advanced lands under Settings** because the right third's centre *is* `settingsX` — `resized()` derives
  row 1's nav group from that one hoisted local and `jassert`s the alignment, so a retune
  cannot drift them apart. Row 2 can use plain per-third offsets because `setResizeLimits`
  pins the minimum width to `kWindowW`, so `panelW` is always exactly that.
  `kControlsH = 2 * kControlsRowH`, and
  `kWindowBaseH` includes the extra row: `getHighwayArea()` subtracts the whole band, so
  growing one without the other silently shrinks the highway + `SettingsPanel`
  CallOutBox (Frame cap 20–60/uncapped default 60; REAPER priority off; Smooth playhead
  off; Renderer
  CPU/GL-session/GL-persist; Output calib −200..+500 ms step 20 (chart) and Input calib
  −50..+250 ms step 5 (detections — finer, since the analysis chain alone is 5–30 ms);
  **Live-mic used** off — whether the *output* calibration also shifts detected pitch, see
  the calibration gotcha; Note Speed 100–400 px/s; Note markings
  Off/Lyric only/Pitch only/Both default Both; Lyrics
  Size 50–200% — applyLyricScale does a delta-based window resize so a user-resized
  window keeps its height; Squash Guard Off/Spacing/Auto-shrink/Hybrid default Off;
  Octave Wrapping on; Pitch Trail on; Pitch Tolerance ±25/50/75/100 cents default
  ±50; Octave Guard Off/Warn only/Warn + correct default Off; Octave Threshold 60–90%
  step 5 default 80; Mic gate; Load MIDI File when no REAPER API). The stats band holds
  **no widgets** — it is painted output only. It briefly carried the take/stem controls in
  a reserved 22 px strip at its top; moving them out shrank `kStatsH` *and* `kWindowBaseH`
  by that same 22 px, which is what kept the highway height unchanged while the window got
  shorter.
- **Actions popup** (`ActionsPanel`, off the Actions button on row 2): TAKE & STEM (Stem
  readout, Analyse stem, Save take, in the order they are used) plus NOTE EDITING (Allow
  edits). The header is NOTE EDITING, not HIGHWAY, because `SettingsPanel` already owns a
  HIGHWAY section covering highway *appearance*. Unlike the other two panels it
  **polls rather than being pushed to** — everything it shows is derived state that moves
  on its own (the transport starts, a sweep advances, a sung pass fills the trail), and the
  user can dismiss the CallOutBox at any moment, so a `juce::Timer` at 10 Hz calls back into
  `canStemModeNow()` / `canSweepNow()` / `canSaveTakeNow()` and the editor holds **no
  pointer into the popup at all**. Those three predicates are the single point of truth and
  replaced the per-button enablement the poll gate used to do — `canEditNow()` joined them
  when Allow edits moved in. What stays in the poll gate is the separate job of forcing a
  *mode* off when its API goes away (`editMode`, `stemMode`), which must happen whether or
  not the popup is open. A sweep started here keeps
  running if the popup is dismissed (a CallOutBox does not block VBlank, so `onFrame()`
  still drives `advanceStemSweep()`); progress goes to the message bar as well as the
  popup's Cancel button, which is the always-visible half of that trade.
- **Settings persistence**: `get`/`setStateInformation` serialise vocalMode, gate,
  octaveGuard, octaveThresh, frameInterval, reaperPriority, octaveWrap, pitchTolCents,
  pitchTrail, smoothPlayhead, autoLead, latencyMs, inputLatencyMs, liveMic, pixPerSec, lyricScale, squashGuard,
  noteMarkings, lyricMode, renderer, stemMode, advEnabled, advClarity, advMinNote,
  advGapMerge, advSplitHyst. `noteMarkings` is the one key whose absent-property default is
  not the quiet option — a pre-feature session opens on Both, because the pitch is the
  reason the setting exists. `octaveGuard`/`octaveThreshold` follow the
  `gateThreshold`/`vocalMode` pattern — no `saved*` mirror, because the audio thread reads
  them — and are clamped on read (0..2 and 0.60..0.90).
  Exception by design: the `OpenGL - session only` renderer choice is never persisted
  (only `OpenGL - persist` writes `savedRenderer = 2`).
- **Smooth playhead** (`smoothPlayheadOn`, Settings → PERFORMANCE, default **Off**): while
  playing, the host reports a new position once per audio block, so with a large buffer
  the highway can only step (4096 @ 48 kHz = ~12 fps, drawn up to one block late).
  `rbsmooth::Estimator` (`SmoothPlayhead.h`) draws a line at the play rate fitted through
  the last 8 reports (mean of position − wall-clock offsets), **not** a re-anchor on each
  report: hosts deliver blocks in bursts (PulseAudio rendered 2048-sample blocks in pairs
  ~15 ms apart), and re-anchoring treated every second report as late, so never-backwards
  held the picture for 5–10 ticks a second (N100, 2026-11-13). It feeds **only**
  `displayPlayTime`, which is what
  `drawTime()` reads; `cachedPlayTime` stays the reported position, so scoring (hop
  timestamps), Save take and everything written to the project are untouched. Safeguards,
  all unit-tested: never backwards while playing (a correction behind the picture is
  waited out), lead past the last report capped at the longest recent gap between reports
  (decaying, ≤ 0.25 s) so a stop or loop end overshoots by about one block (one burst) at
  most, a report > 0.15 s off the line snaps (seek, loop wrap), a late block is caught up
  at 1.5× rather than jumped, a rate change starts a new line, stopped = exactly the
  reported position. Following the average rather than the newest report lets the picture
  sit up to ~a frame behind the newest one; the audible-lead measurement is taken against
  the drawn position, so it compensates that too. REAPER path only (`smoothingNow()`), since the play state that resets
  it is a REAPER poll. The idle-repaint gate keys on `displayPlayTime`, so with it on the
  Frame cap becomes the only limit. While smoothing, the stats time readout shows the
  estimate **without milliseconds** (neither the per-block steps nor the ms-scale estimate
  error are worth showing); stopped it is always the exact position. Off by default out of
  caution about new per-frame behaviour, not accuracy: unsmoothed is the one that is late.
  The large-buffer hint names it and stops judging while it is on.
- **Transport**: click-to-seek on the highway, Left/Right arrows & `<<`/`>>` = ∓5 s
  (`SetEditCurPos`), Up/Down = play-rate step 0.1× (0.1–4×, `CSurf_OnPlayRateChange`).
  All no-ops outside REAPER.
- **Note pitch editing** (Allow edits, in the Actions popup under NOTE EDITING; requires
  `reaperApi.canEdit()`, surfaced as `canEditNow()`): drag a bar
  vertically, snapped to semitones; preview mutates the in-memory `NoteInfo` (chart
  reloads are suppressed while dragging); `mouseUp` commits via `MIDI_SetNote` inside an
  undo block + `MarkTrackItemsDirty`, then forces a clean reload (`lastStateCount = -1`).
  Drags clamp to visible lanes ∩ pitch 1..95 so a note can never land on a reserved
  marker pitch. Pitch only — timing/lyrics untouched, so `sourceNoteIndex` stays valid.
- **Save take as MIDI** (`saveCurrentTake()` in PluginEditor.cpp + `src/TakeExport.h/.cpp`,
  requires `reaperApi.canExportTake()`): the **Save take** button in the Actions popup
  (enabled via `canSaveTakeNow()` only when stopped with a non-empty trail — stopping is
  what freezes the trail) segments `pitchTrail` via `rbtake::segmentPitchTrail` (pure,
  unit-tested: 120 ms min note, 80 ms same-pitch gap merge, 20 ms spacing when notes
  butt, 0.65 st split hysteresis, clamp 1..95) and writes one MIDI item (vel 96, ch 0,
  PPQ via `MIDI_GetPPQPosFromProjTime`) on a new track `RB Vocal Sing YYYYMMDD HHMM`
  directly below the plugin's track (`reaperHost->getReaperParent(1)` at click time;
  fallback = end of project), all inside one undo block, then forces a clean reload.
  Feedback via a ~4 s amber message-bar flash (`flashMessage`/`flashUntil`) that
  outranks chartStatus *and* the frame-drop warning, and participates in the
  idle-repaint gate so it appears/expires while the transport is idle. Notes are written
  at **raw project time regardless of Calibration** (2026-08-03) — the chart has to line
  up with the audio waveform and stay neutral about the monitoring latency of this rig or
  the target console. Design and findings come from the 2026-07 take-export work.

- **Stem readout** (Stem readout toggle in the Actions popup, requires `reaperApi.canAnalyzeOffline()`):
  while the transport is **stopped**, reads the plugin's own track through a REAPER
  AudioAccessor (`rbstem::AudioReader`) and reports the pitch of the *stem under the edit
  cursor* — no playback needed. `updateStemReadout()` runs on the 20 Hz poll gate, and only
  when the cursor actually moved, so parking costs nothing. Each position gets a
  **fresh `rbpitch::Detector`** (`stemDetector`, never the live instance) over a 150 ms
  window centred on the cursor: 150 ms because the octave guard needs `kOctaveRunHops`
  consecutive voiced hops before it fires, so a single window would leave it silently dead
  in the one mode built to find octave errors. Hold decay is off (`holdCycles = 0`) so
  silence reads as silence — the same rule the pitch trail follows.
  The result is filed into `detHistory`, so the entire stats band, the octave chip and the
  arrowhead follow it through their existing paths with no new draw code. **The one
  behaviour change:** while the readout is active, `updateNoteHits()` stops writing
  `detHistory` from the hop queue (it still drains it), because input monitoring keeps
  delivering mic hops with the transport stopped and the two sources would fight at ~94 Hz.
  `lastPaintHeardPitch` joined the idle-repaint gate for the same reason the mode exists:
  nothing reaches the audio thread while stopped, so `currentMidiFloat` never moves while
  the readout changes at every cursor position.
- **Advanced tuning** (`advTuningEnabled` + four values): loosens detection and
  segmentation for rough material - a clarity-gate override plus the three
  `rbtake::SegmentationParams` figures. **Gated behind one master switch, off by default.**
  The switch, not the defaults, is the safety guarantee: with it off the values are never
  read, so a future knob added with a wrong default still cannot change an existing
  install. Deliberately *not* keyed on **Live-mic used** - that answers a question about
  the rig and gates the calibration offset, so wiring detection sensitivity to it would
  mean flipping a timing control silently retuned the detector. The Settings **Mic gate**
  stays outside the panel and applies to every source in both states: it is the volume
  control users already know, and a second gate would be two controls for one value.
  `detectorParams()` and `segmentationParams()` on the processor are the single place the
  switch turns into numbers, so the three detection paths and the export cannot drift.
  Lives in its own **Advanced** popup (`AdvancedPanel`) on controls row 2, directly under
  the Settings button — near it because the two are siblings, but not *inside* Settings:
  four more rows there would push that panel into permanent scrolling, and
  these knobs can make detection worse. The four sliders grey out while the switch is
  off, so "does nothing until enabled" is visible rather than something to remember.
  Unlike `SettingsPanel` it needs no `Callbacks` struct — every value it edits is a
  processor atomic, so it reads and writes them directly, and re-reads after Restore.
- **Stem sweep** (**Analyse stem** button in the Actions popup, below the Stem toggle it
  depends on): reads the whole stem
  offline and fills `pitchTrail` from it, so **Save take works unchanged** and writes a
  reference MIDI with no playback and no singing. Runs on a third `rbpitch::Detector`
  (`sweepDetector`) configured with the **live settings including the hold decay** — an
  offline sweep and a real-time pass over the same audio must agree, and a hop whose gate
  is open but whose clarity was rejected publishes a held pitch that the trail records,
  so a different `holdCycles` here would silently diverge the two. Trail samples are raw
  project time anchored at the window centre, like the live path.
  Sweep bound: `min(accessorEnd, songEndTime)` — the accessor spans every item on the
  track, so a stray clip far down the timeline would otherwise scan everything up to it.
  **Both loaders now read the EVENTS `[end]` marker before their no-vocal-track early
  return**, since charting from scratch is exactly the case with no PART VOCALS track and
  the failsafe was previously unavailable there.
  Chunked across `onFrame()` at `kSweepBudgetSec` (20 ms) per frame with a percentage in
  the message bar (and on the button, which doubles as Cancel): a 4-minute stem is ~22k detections,
  and every REAPER call has to stay on the message thread, so a blocking loop would
  freeze the host and a background thread would buy nothing without a handoff. Playback
  starting mid-sweep abandons it rather than blending a half-swept, half-sung trail.

---

## Performance lessons (hard-won — do not relearn)

Full history and the forward-looking plan live in the local 2026-07 paint-phase notes.
The conclusions that must survive:

1. **Polling is decoupled from rendering.** The old 30 fps "message-pump ceiling" was
   actually per-tick REAPER API calls; VBlank repaints + a ~20 Hz API gate fixed it.
   Keep any new REAPER call inside the poll gate in `onFrame()`.
2. **Paint self-limits.** Idle-repaint gating (no repaint when nothing changed) + the
   paint-budget duty-cycle cap (`effInterval = max(target, lastPaintSeconds × kBusyFactor)`
   behind the "REAPER priority" toggle) keep the host responsive at large window sizes.
   Don't remove these; retune them if the renderer changes.
3. **DO NOT cache solid fills into a `juce::Image`.** Tried (highway background/grid) and
   reverted: on JUCE's CPU renderer `drawImageAt` is read+write per pixel while
   `fillRect`/`drawHorizontalLine` are write-only — the cache was slower. Image caching
   only pays where per-call CPU cost is high (text/glyphs may qualify — measure before
   trying; the 2026-07 paint phase ruled it out on the evidence in §7 below).
4. **JUCE 8 minimal port does not work** (attempted June 2025, reverted). D2D-by-default
   invalidates all the GDI-tuned throttle constants, and JUCE 8's GDI fallback is also
   slower; GL toggle crashed on top of D2D. A future upgrade must rebuild the paint
   pipeline D2D-natively and re-profile — treat as a project, not an upgrade.
5. **OpenGL toggle (shipped, experimental)** uses `attachTo` with component painting, so
   JUCE's GL thread holds the MessageManagerLock around `paint()` — existing chart reads
   stay thread-safe as-is. The *full* decoupled `renderOpenGL()` pivot removes the MM
   lock and therefore **requires an immutable chart snapshot** — skipping that sync would
   crash.
6. **Scrolling lyric blur** was mostly a frame-rate problem (halved by 60 fps). Word
   pills + sub-pixel GlyphArrangement are kept; 80 px/s scroll and 8× outline text were
   tried and reverted (broke highway sync / cost too much).
7. **Profile (and run) Release builds.** Debug's software rasterizer is ~9× slower per
   pixel — a 2315×1280 playing frame measured 32.7 ms in Debug vs **3.6 ms** in Release
   (2026-07-17), and every "paint problem" measured in Debug was mostly that. The
   `RB_PAINT_PROFILE` CMake option (OFF by default, works in both configs) adds
   per-section paint EMAs + drawHighway sub-timers to the status bar, the frame-accounting
   triple (`drawn/wanted/ticks`), and an 'S'-key
   window-size preset cycle; sub-timers showed the background fill dominates and note
   bars/label text are ≤ 2 ms even in Debug — so §d1 (text image cache) and the
   Harmonies scan merge are ruled out (2026-07 paint phase).
8. **A modelled frame rate is not a frame rate.** The status bar's `fps` was for a long time
   derived from how long `paint()` took, never from frames actually drawn — which is blind
   to the whole class of faults where paint is fast and the frames simply never arrive.
   JUCE defers editor repaints to `WM_PAINT`, and Windows delivers that only when the host's
   message queue is empty, so a REAPER playhead drag froze the highway while the bar
   reported a serene 60. Delivery can only be counted at `paint()`; when a new perf signal
   is about what the user *sees*, measure it there rather than inferring it (2026-08-29
   scrub-redraw work).
9. **The Frame cap quantises to the display's refresh rate.** `onFrame` is VBlank-driven, so
   an accepted frame interval is always a *whole number of refreshes*: the gate delivers
   `refresh / ceil(refresh / cap)`. A 60 fps cap gives 60 on a 60 Hz panel but
   `144 / ceil(2.4)` = **48** on a 144 Hz one — the same plugin, same settings, two monitors
   (measured 2026-08-29, and it reproduced the reading on both). The achievable rates on a
   144 Hz panel are 144, 72, 48, 36, 28.8 and nothing between. Note the shipped dropdown has
   its own trap: **50 fps on a 60 Hz display delivers 30**, a factor of two.
   `kFrameSlack` (10 % of the interval, applied to the requested cap only and never to the
   REAPER-priority budget floor, which is load-shedding rather than cadence) is still needed,
   but only for the *equal* case, where a strict comparison against a jittery clock beats
   between one and two refreshes. It cannot touch the unequal case — `ceil()` does not care
   whether the bound is 15 ms or 16.667 ms when the refresh period is 6.944 ms.
   **Deliberately not fixed.** Accumulating the target (`lastFrameTicks += frameGate` rather
   than `= now`) would alternate 2, 3, 2, 3 refreshes and average out to the requested 60 —
   at the cost of uneven pacing, which is exactly the 2:3:2:3 judder pattern. A scrolling
   highway is the worst case for that, so evenly-paced 48 is the better picture and
   "Uncapped" already exists for anyone who wants all 144. Documented in README instead.
10. **Force the paint; do not wait for `WM_PAINT`.** `repaint()` only queues a region — the
    peer flushes it at the next VBlank and the drawing then waits for `WM_PAINT`, which
    Windows synthesizes only once the thread's queue is otherwise empty. Our editor is a
    child window on REAPER's UI thread, so dragging the playhead froze the highway for the
    length of the drag. `getPeer()->performAnyPendingRepaintsNow()` as the **last statement**
    of `onFrame()` fixes it: it flushes the deferred region and retrieves the paint with a
    *filtered* `PeekMessage`, which is not subject to that ordering. JUCE documents the
    method for exactly this ("audio plugins where the host's event loop is out of our
    control"). It sits inside the idle gate and downstream of the throttle, so it can only
    force frames already decided on. Skipped under OpenGL (own thread, never waits on
    `WM_PAINT`) and under **REAPER priority** — that switch means "yield the shared UI
    thread", and this is the one thing that takes host time back, so it is the escape hatch
    instead of a new setting. Last statement is not stylistic: `PeekMessage` can dispatch
    sent messages, so the editor can be destroyed inside the call. Measured 9→14 of 15
    wanted frames during a scrub, with no REAPER lag (2026-08-29).
    Removing the tick-rate starvation verdict was part of the same change: once every tick
    that happens produces a real frame, a low tick rate no longer predicts a bad picture.

---

## Build

```
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug
```

(from the repo root)

A profiling build goes in its own directory so it never becomes the one you deploy by
habit, and must be **Release** — Debug's rasterizer is ~9× slower per pixel, so paint and
frame timings measured there mean nothing (Performance lessons §7). `cmake-build-*` is
already gitignored; `build_prof` is not.

```
cmake -B cmake-build-profile -DCMAKE_BUILD_TYPE=Release -DRB_PAINT_PROFILE=ON
cmake --build cmake-build-profile --config Release
```

Output: `build/RBVocalSing_artefacts/Debug/VST3/Rock Band Vocal Sing - Reaper.vst3`
(bundle name from `PRODUCT_NAME` in `CMakeLists.txt`).

Install: `scripts\deploy_plugin.bat` (optionally `-Config Debug`, `-NoRestart`) —
builds Release, closes REAPER gracefully (the user answers any save prompt; REAPER
locks the installed DLL), then an elevated stage (UAC prompt) removes **every** copy
of the bundle under `C:\Program Files\Common Files\VST3` and installs the fresh one,
and REAPER restarts unelevated. The remove-all step exists because a stray nested
copy (`VST3\Release\VST3\…`) once shadowed the real install with the same plugin ID
and a stale build was tested against for a day (2026-07-19). Manual alternative:
copy the `.vst3` into `C:\Program Files\Common Files\VST3` and re-scan in REAPER.

---

## Testing

Catch2 unit tests (`RBVocalSingTests` target, `tests/*.cpp`) exercise the processor's
public API directly — pitch detection, chart loading (Solo + Harmonies), settings
persistence — plus the take-export segmenter (pure functions in `src/TakeExport.h`,
tested without any plugin scaffolding) and the highway pitch-axis rules
(`src/HighwayRange.h`, likewise pure — `tests/HighwayRangeTests.cpp`), the slide-connector scoring
(`src/SlideHits.h` — `tests/SlideHitsTests.cpp`: the exact sub-interval where a rising or
falling line passes the sung pitch, clipping to hop and gap, flat and zero-width gaps), the vocal-percussion rules
(`src/PercussionHits.h` — `tests/PercussionHitsTests.cpp`: midpoint clipping at the tightest
real spacing, a gate already open across a window is not a tap, the overlap flag's running
end-time maximum, and a miss never shown while its window is still drawn open), the
note-marking yield
rule (`src/NoteMarkings.h` — `tests/NoteMarkingsTests.cpp`, whose load-bearing cases are the
two that show the clearance is geometry rather than a semitone count: a harmony one semitone
under Main is unlabelable at *any* lane height, while at two semitones the same pair resolves
differently on a tall axis than a short one), the octave numbering
(`tests/NoteNamingTests.cpp` — middle C is C3 and the vocal band reads C1–C5; it exists
because an off-by-one octave looks like a perfectly plausible note name on its own), the
Smooth-playhead estimator (`src/SmoothPlayhead.h` — `tests/SmoothPlayheadTests.cpp`,
simulating the 4096-sample rig that found the problem: the picture moves on every frame,
never backwards, never more than a block ahead, and seeks snap; plus the N100's paired
block delivery, which the first version stalled on - 158 of 184 frames moved), the
frame-health rule
(`src/FrameHealth.h` — `tests/FrameHealthTests.cpp`, whose load-bearing cases are the two
*non*-faults: a low Frame cap being honoured, and the REAPER-priority budget throttling on
purpose, either of which misreported would make the warning noise), the tooltip
placement rule (`src/TooltipBounds.h` — `tests/TooltipBoundsTests.cpp`, which sweeps every
cursor position over a minimum-width editor against the widest tooltips the layout can
produce and asserts the box never contains the cursor), the slider-tooltip ordering rule
(`tests/SliderTooltipTests.cpp` — pins that a `juce::Slider`'s children inherit its tooltip
only when it is set before the style calls), the offline stem
reader (`tests/StemAudioReaderTests.cpp`, driven through a fake REAPER API — the
null-guards, accessor lifetime and double-to-float read path are all checkable without
REAPER, but the function-pointer *signatures* are not) and the extracted
detection front end (`tests/PitchDetectorTests.cpp`, which pins a standalone
`rbpitch::Detector` bit-for-bit against the `processBlock` path — if those ever diverge, an
offline stem sweep would disagree with a real-time pass over the same audio). Piece A is
a pluginval black-box smoke script.

`tests/DetectionLatencyTests.cpp` is a *measurement* test rather than a pass/fail one:
it drives `processBlock` with synthesized onsets, legato pitch steps and gate closes,
then prints how late each was reported (via Catch2 `WARN`, so the numbers surface on a
passing run). Its bounds are expressed in hops, not milliseconds, because every figure
comes out identical in hops across host rates. Read the numbers before changing anything
in the detection front end — they are how the window-centre anchor and the phrase-edge
vs mid-phrase asymmetry were established.

```
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug --target RBVocalSingTests
& "build/RBVocalSingTests_artefacts/Debug/RBVocalSingTests.exe"   # all pass

cmake --build build --config Debug                                 # plugin still builds
scripts/run_pluginval.ps1                                          # exits 0
```

`scripts\run_tests.bat` chains the first three commands (configure + build + run) in
one step for fast local iteration — plain batch, not PowerShell, so it needs no
`-ExecutionPolicy` flag. A GitHub Actions workflow (`.github/workflows/tests.yml`) runs
the same build+test on every push/PR (separate from `release.yml`, which only builds on
tagged releases).

CI per platform — note that **only Windows is tested on every push**:

| Workflow | When | Builds | Tests + pluginval |
| --- | --- | --- | --- |
| `tests.yml` | every push / PR | Windows, Debug tests only | tests |
| `dry-run-mac-linux.yml` | by hand (Actions → Run workflow) | macOS universal + Linux, Release | both |
| `release.yml` | a GitHub release is created | Windows + macOS + Linux VST3 zips | neither |

Run the dry run before cutting a release, and after any change that touches includes,
`<cmath>`, or the CMake setup — those are where the compilers disagree (see the
cross-platform gotcha). It is manual rather than per-push because the macOS job is slow
and almost every change is caught by the Windows tests anyway. A release can be rehearsed
with a throwaway *pre-release*; a *draft* does not trigger `release.yml`. The release
jobs run in parallel; only the Windows job writes the release notes, the others attach
their zip with `gh release upload`. Every release asset is a single zip of the `.vst3`
bundle.

Any deliberate chart-loader behaviour change must update the fixtures in
`tests/ChartLoaderTests.cpp` in the same commit.

No `[!mayfail]` cases remain. The convention, should it be needed again: tag a test
`[!mayfail]` to assert the fixed/correct behaviour for a known bug — it's allowed to
fail until the bug is fixed elsewhere, then starts passing with no test-file changes;
remove the tag in the same commit as the fix to lock it into CI. (The three historical
cases — CODE_REVIEW 1.2 high-sample-rate pitch, 2.1 mixed suffix flags, 1.4 songEndTime
fallback — were fixed and un-flagged in the 2026-07-17 patch series.)

---

## Dev tools (`_dev_tools/`, gitignored)

Standalone local scripts for inspecting things the plugin can't show from inside itself.
Not part of the build, not shipped, no dependencies beyond a stdlib Python 3.

```
python _dev_tools/midi_vocal_dump.py <file.mid> [--lyrics]
```

**`midi_vocal_dump.py`** — reads a `.mid` the way `ChartLoader.cpp` does and reports why a
chart would load wrong: text events counted **by meta type** (the type-1 vs type-5
distinction the loader turns on) split into lyric-looking vs bracketed, the note histogram
separating singable notes from marker pitches (flagging pitch 1), the pitch range the
highway would render, and the 50 ms lyric match replayed both as the loader behaves today
and as it would with type-1 accepted. Use it whenever an imported chart misbehaves — it
turns "lyrics don't show" into a count. It is also the acceptance check for the two
chart-loader bugs recorded in CLAUDE.local.md.

Drop `.mid` files into `_dev_tools/` or `_upcoming/` to inspect them; both are gitignored,
so nothing an author sends for review can be committed by accident.

---

## Known gotchas

- **Three timelines exist — decide which one any new feature is on.** Raw project time
  (`cachedPlayTime`, `currentPlaybackTime`, `HopSample::time`, chart `NoteInfo` times);
  the *drawing* timeline `t = drawTime()` = `displayPlayTime - drawingOffsetSec()`, where
  `displayPlayTime` is `cachedPlayTime` unless Smooth playhead is estimating; and the
  *detection* timeline `cachedPlayTime - detectionOffsetSec()`. The two offsets are
  independent settings and are equal only by coincidence (see the next gotcha); never
  substitute one for the other, and never inline `latencyOffsetMs` in place of either —
  both helpers carry conditions the raw field does not. The rule: **drawing `t`** for chart
  geometry; **detection time** for anything that pairs detected pitch with chart notes;
  **raw** for anything written into the project or reported as a project position
  (`SetEditCurPos`, `MIDI_SetNote`, the take export, the stats time readout). Audio-thread
  data arrives raw and must be shifted where it is consumed on the message thread. Check a
  new feature against the existing consumers: chart geometry in
  `drawHighway`/`drawLyricStrip` = drawing `t`; `updateNoteHits()` scoring = detection
  time; the arrowhead, its visual-snap scan and the whole stats band (pitch, note name, Hz,
  traffic light) = drawing `t`, with the *pitch* itself fetched through `heardDetection()`
  so it is the sample belonging at `t` rather than the newest analysed; `hitTestNote` =
  drawing `t`; click-to-seek = drawing `t` as input producing a raw project time (screen x
  maps to that note's own time, satisfying both halves of the rule); `<<`/`>>` and
  arrow-key seeks = raw (relative ±5 s on the real transport); `pitchTrail` = stored raw,
  shifted by `detectionOffsetSec()` in `drawHighway`; take export and the stats time
  readout = raw. Bit us 2026-08-03: the trail stored raw hop times but was drawn against
  `t`, so at +200 ms the contour drew 200 ms right of the playhead and every scoring
  sub-interval fell outside `[t0, t]` — and the first fix over-corrected by storing
  calibrated times, which leaked the offset into the exported MIDI.
- **Score hops on their own timestamps, never against the frame's `[t0, t]`.**
  `updateNoteHits()` walks every drained hop in order; each hop's state holds from its time
  to the next hop's (`lastHopT`/`lastHopMidiF`/`lastHopVoiced` carry it across frames), and
  the frame clock only decides *whether* to score (playing, no discontinuity). It used to
  clip to `[t0, t]` and skip hops dated at or before `t0` as "already accounted for" - but
  each hop is drained exactly once, and hops are *routinely* dated before `t0`: a hop is
  filed at its window centre, ~16 ms before the block that produced it, while `t` is that
  block's start (`currentPlaybackTime`). Measured in REAPER at 128-sample blocks
  (2026-11-10): **68% of hops skipped at 48 fps, 98% uncapped** - the faster the UI, the
  worse - so the trail and Save take saw a third of the detections at best, the hit spans
  degraded to about one sample per frame, and percussion taps (a single edge hop) missed
  at random. The trade: the gold now ends at the newest hop, ~16-30 ms short of the
  playhead, which the playhead clip makes invisible. A `t == t0` frame no longer returns
  on the REAPER path either (it dropped its drained hops outright); the file fallback keeps
  it as its only "stopped" signal.
- **Calibration is two numbers, because it compensates two different physical delays.**
  Split 2026-08-08 (`latencyOffsetMs` + `inputOffsetMs`); before that one slider did both
  jobs and could not satisfy them at once.
  - **Output calib** (`latencyOffsetMs`) — how late the song reaches the listener's ears.
    Shifts the **chart**, via `drawingOffsetSec()`.
  - **Input calib** (`inputOffsetMs`) — how late a detection is *filed*: mic/interface
    input latency plus the analysis chain. Shifts **detections**, via
    `detectionOffsetSec()`. Non-obvious and the reason the split was needed: the analysis
    chain alone contributes 5–30 ms that has no counterpart on the output side, so forcing
    the two equal means either the chart drifts off the song or the trail drifts off the
    chart. Users hit this by dragging the *chart* early to meet a late trail.
  - **Live-mic used** (`liveMicInput`, default off) still cancels the *human* round trip:
    a singer hears late and therefore sings late, so the output offset is added on top of
    the input offset for detection. A machine source — vocal stem, ReaSynth, a recorded
    take — reaches `processBlock` at true project time and never made that trip. Not
    auto-detected on purpose: a mic and a stem are the same float buffer, and
    `I_RECARM`/`I_RECMON` false-positive on the still-armed track you just recorded on.
  - `detectionOffsetSec()` = `inputOffsetMs + (liveMic ? latencyOffsetMs + lead : 0)`, and
    `drawingOffsetSec()` = `latencyOffsetMs + lead` **while playing, 0 while stopped**, where
    `lead` is `appliedLeadSec()` (0 unless Compensate REAPER latency is on) — both in
    PluginEditor.h, each the single point of truth for its timeline. Both offsets at 0
    reproduces pre-split behaviour, which is what a pre-split saved session loads as
    (`inputLatencyMs` absent → 0).
  - The take export is immune to both (raw project time in every mode).
  - **REAPER's render-ahead lead is measured, not calibrated** (2026-11-12). While playing,
    the drawn position comes from `processBlock`, i.e. the audio being *rendered*, and
    REAPER renders ahead of what is *heard*: by the output buffer plus driver buffering, and
    on tracks without live input monitoring by anticipative FX processing. Measured on
    Windows at 48 kHz: 52 / 305 ms (128 / 2048 blocks, anticipative off), 270 / 675 ms (on).
    Before this, Output calib silently absorbed it, and every stop stepped the picture back
    by it (the cursor is the true audible position and the output offset drops on stop).
    `rblead::LeadFilter` (`AudibleLead.h`) takes `displayPlayTime - GetPlayPosition()` once
    per poll while playing (median of 9, 2 settle samples per pass, |x| > 2 s discarded);
    `appliedLeadSec()` adds it to `drawingOffsetSec()` while playing, and to
    `detectionOffsetSec()` for a **live mic only**, ungated like the output offset there
    (a singer hears and sings late by it; a stem's audio at render time T *is* the note at
    T). It is measured against `displayPlayTime` - the value actually drawn - so it is the
    right correction in either Smooth playhead mode and never feeds back on itself.
    `heardDetection()`'s lead picks it up through the two helpers with no change. Behind
    **Compensate REAPER latency** (`autoLead`): a session saved without the key loads it
    **off if it had a non-zero Output calib** (`rblead::autoLeadForSession`), because that
    calibration already contains the lead and would compensate twice.
- **The output calibration must not apply while the transport is stopped.** While stopped,
  `cachedPlayTime` is the edit cursor — a true project position with no audio in flight, so
  there is no monitoring latency to cancel. Applying it anyway drew the chart
  `latencyOffsetMs` away from the cursor, which made the natural verification move (park
  the cursor on a note start, check the note is on the playhead line) report a sync error
  that did not exist; a user found the plugin this way at −60 ms, where a 1/32 note was
  displaced by roughly its own length (found 2026-08-08). `drawingOffsetSec()` gates on
  `lastIsPlaying`, and only on the REAPER path — the file fallback's host playhead only
  advances during playback, so it counts as always playing. Two consequences worth knowing:
  the chart visibly shifts by the calibration on every play/stop transition (so
  `lastIsPlaying` is in the idle-repaint gate — it is a *paint input* now, and a
  stop-in-place changes nothing else the gate watches), and trail-vs-chart alignment is
  unaffected in both states because both are mapped through the same `t`.
- **The octave rival is one-directional evidence, and weaker than it looks.** A peak near
  `bestTau / 2` is worth something because a signal periodic at τ is *not* periodic at τ/2
  — but only when it is cleanly periodic and fundamental-dominant. Two common cases break
  that and produce a rival with the pitch entirely correct: a pitch glide (the 768-sample
  window spans two notes, so consecutive periods differ and nsdf(τ) is damped) and a vowel
  whose first formant sits near H2 (the waveform genuinely has a strong quasi-period at
  τ/2). Hence `kOctaveRunHops` — the rival must outlast a transition, which contaminates
  about `kPitchWindow / kPitchHop` = 3 hops. Do **not** "complete the symmetry" by adding a
  2τ check for octave-high errors: a peak at 2τ always exists for a periodic signal, so it
  carries no information at all. Found the hard way — Warn mode lit up glides and
  mid-sustain moments on a real vocal before the persistence filter existed (2026-08-27).
- **The octave-rival ratio has a ceiling at the key threshold (0.93), and it is not
  obvious.** An octave-low error can only *happen* when the walk skipped the run at the
  true period T, i.e. `nsdf(T) < 0.93 × globalMax`; with 2T the tallest peak that forces
  `ratio = nsdf(T)/nsdf(2T) < 0.93`. So a genuine error can never score above ~0.93, and a
  threshold set near there catches only the mildest damping — which is exactly how the
  first constant (0.85) came to miss a clear error on real material. Any future retune must
  respect that the usable band is roughly 0.60–0.90, not 0–1. The setting range is built
  around this.
- `DEF_CLASS_IID(IReaperHostApplication)` must appear in exactly **one** .cpp file.
  It is in `PluginProcessor.cpp`. Do not add it to any header.
- `#define NOMINMAX` must precede any Windows headers to avoid `min`/`max` macro conflicts
  with `std::min` / `std::max`.
- `setIHostApplication` may never be called (other DAWs). Always guard with
  `reaperApi.isLoaded()` before calling any function pointer.
- All REAPER API calls are message-thread only. Never call them from `processBlock`.
- `MIDI_GetProjTimeFromPPQPos` converts PPQ to absolute project seconds correctly across
  tempo changes. Never compute time from PPQ with a fixed tempo.
- `msglen` in `MIDI_GetTextSysexEvt` is in/out: set it to buffer capacity before the call,
  then it contains the actual byte count after. Always null-terminate manually.
- `CStringA` in `reaper_vst3_interfaces.h` is `typedef const char8* CStringA` from the
  bundled VST3 SDK — plain `const char*`, no ATL required.
- Never call height-only `g.setFont (12.0f)` in paint code — it keeps the typeface
  *style* of whatever font is currently in the Graphics context, so text silently
  flips bold/plain depending on which section drew first (bit us 2026-07-18: the top
  lyric strip's bold font leaked into the highway labels in Scrolling mode only).
  Always pass a full `juce::Font (size, style)`.
- Keep **user-visible string literals ASCII-only**. MSVC compiles this project's source
  in the system ANSI codepage (no `/utf-8` flag) while JUCE decodes `const char*`
  literals as UTF-8 — so an em dash or `→` in a literal renders as mojibake (bit us
  2026-07-20: the take-export flash message). Comments can use any Unicode; strings the
  user sees cannot.
- **Three compilers build this, and only MSVC runs on every push.** macOS is Clang +
  libc++, Linux is GCC 11 + libstdc++ (Ubuntu 22.04, chosen for its older glibc), and each
  accepts things the others reject. What has broken the Linux/macOS build so far
  (2026-11), all of it invisible on Windows:
  - **`std::sqrtf` / `std::log2f` / `std::roundf` do not exist in GCC 11's libstdc++.** Use
    `std::sqrt` / `std::log2` / `std::round` — with a `float` argument they pick the float
    overload, so the result is bit-identical. Same for every `<cmath>` `...f` name.
  - **Include what you use, especially in the pure JUCE-free headers.** `NoteMarkings.h`
    used a bare `size_t` with only `<vector>` included; MSVC and libc++ leak the name
    through `<vector>`, libstdc++ does not. The plugin TUs never notice because
    `JuceHeader.h` comes first — only the unit test that includes the header on its own
    fails. Use `std::size_t` and `<cstddef>` (`<cstdint>` for fixed-width ints).
  - **macOS: `CMAKE_OSX_DEPLOYMENT_TARGET` is set in `CMakeLists.txt` before `project()`
    and exported as `MACOSX_DEPLOYMENT_TARGET`.** JUCE builds its `juceaide` helper in a
    nested configure that does not forward the CMake variable, so without the environment
    variable it targets the build machine's own SDK, where JUCE 7.0.12's
    `CGWindowListCreateImage` call is unavailable (macOS 15+). Don't move it into the
    workflow.
  - Clang builds print ~360 warnings (JUCE's recommended warning set: float `==`,
    sign/int-float conversions, `switch` coverage, shadowing). Reviewed 2026-11 and left
    alone: the float comparisons are change-detection against a stored copy, where exact
    `==` is correct. Only an `error:` line matters.
  - A downloaded macOS build is quarantined and reported as *"damaged"* — the release is
    unsigned, so the README's install steps carry the `xattr` fix.
- The Settings CallOutBox must stay **editor-parented** (`this`). A `nullptr`/desktop
  parent was tried twice (2026-07-18) to stop the panel clipping at small window
  heights, and reverted both times: (1) a desktop window doesn't inherit the host's
  editor scale transform, so its text renders visibly smaller; (2) compensating with
  `setTransform` — even the residual `editorScale / display->scale` with pre-divided
  target/fit rects — still rendered wrong on a mixed-DPI two-monitor setup (worked on
  the 100% monitor, glitched on the high-DPI one). Tall panels scroll inside
  `SettingsScroller` (a Viewport wrapper) instead.
- **A tooltip box must never contain the cursor, or it flickers.** `TooltipWindow::mouseEnter`
  hides the tip when the pointer lands on it, and the 500 ms re-show window in
  `TooltipWindow::timerCallback` immediately puts it back in the same place — a hard
  flicker loop. `TooltipLAF` overrides `getTooltipBounds` **only** to enlarge the font
  (JUCE 7 has no `getTooltipFont` virtual, so placement and drawing must agree on the text
  size); the geometry itself must stay JUCE's, and now lives in `rbtip::tooltipBounds`
  (`src/TooltipBounds.h`, pure + unit-tested) so it cannot drift again. The rule that
  matters is the **vertical flip past the midpoint** — wholly above the cursor or wholly
  below. A hand-written version once placed the top edge 6 px *above* the cursor, leaving
  only the horizontal offset between them, and clamping to the parent removed even that:
  the box overlapped for cursor x in `[W - w, w]`, non-empty whenever the tooltip is wider
  than half the window. Since `kWindowW` (600) is also the *minimum* width and text wraps
  at 400 px, that hit long tooltips at the default size and vanished on a wide window,
  which made it look intermittent (found 2026-08-29). Note also that JUCE only sets
  `windowIgnoresMouseClicks` on a *desktop*-parented tooltip: ours is an editor child, so
  it is given `setInterceptsMouseClicks (false, false)` explicitly, or it would swallow a
  click on whatever it covers.
- **A `juce::Slider`'s tooltip must be set *before* `setSliderStyle`/`setTextBoxStyle`.**
  A slider is not one component: those two calls recreate the value box — and, for
  `IncDecButtons`, the `+`/`-` buttons — as children, copying the slider's tooltip *as it
  is at that moment* (`Slider::Pimpl::lookAndFeelChanged`). Set it afterwards and only the
  slider *body* has it, which on a stepper is the one part the mouse never touches, so the
  tooltip appears solely on the row's `Label`. Every stepper in Settings and Advanced
  shipped that way (found 2026-08-29). `PanelBase::setupStepper` now owns the ordering for
  the ten stepper rows; Mic Gate is `LinearHorizontal` so it cannot use the helper and
  fixes the ordering at its call site. `tests/SliderTooltipTests.cpp` pins the JUCE
  behaviour both directions, so an upgrade that changed it fails there rather than
  silently costing the tooltips again. Note this is unrelated to the placement gotcha
  above — same symptom area, different cause.
