#include "PluginEditor.h"
#include "EditorVisuals.h"
#include "PitchWrap.h"

// The painted bands under the highway: the stats panel (time, detected pitch, traffic
// light, octave-guard chip), the status bar and the message bar.

// ─── Stats panel ──────────────────────────────────────────────────────────────

// `t` is paint's drawn time: the pitch, note name, Hz and traffic light all describe the
// audio being heard at the playhead line (heardDetection), so the notes they are scored
// against are the ones drawn there. The time readout alone is the raw transport position.
void RBVocalSingAudioProcessorEditor::drawStats (juce::Graphics& g,
                                                  juce::Rectangle<int> area,
                                                  double t)
{
    g.setColour (kStatsBg);
    g.fillRect  (area);

    g.setColour (juce::Colour (0xff222233));
    g.drawHorizontalLine (area.getY(), (float) area.getX(), (float) area.getRight());

    // One detection drives the whole band, so the light can never disagree with the note
    // name beside it. Hz is recomputed from the fractional pitch instead of carrying the
    // frequency across the hop queue: it is the exact inverse of the processor's own
    // conversion, so the displayed value is unchanged at the precision shown.
    const TrailSample heard = heardDetection();
    const float midiF = heard.pitch;
    const int   note  = midiF >= 0.0f ? juce::jlimit (0, 127, juce::roundToInt (midiF)) : -1;
    const float hz    = midiF >= 0.0f ? 440.0f * std::pow (2.0f, (midiF - 69.0f) / 12.0f) : 0.0f;

    // Content is capped at kWindowW so it does not stretch with the window. The band is
    // painted output only.
    const int contentW = std::min (area.getWidth(), kWindowW);
    auto row = area.withWidth (contentW).reduced (8, 6);

    // ── Time ────────────────────────────────────────────────────────────────
    auto timeCol = row.removeFromLeft (200);
    const auto fmtTime = [] (double sec) -> juce::String {
        const int totalMs = (int) (sec * 1000.0);
        return juce::String::formatted ("%02d:%02d.%03d",
                                        totalMs / 60000,
                                        (totalMs % 60000) / 1000,
                                        totalMs % 1000);
    };
    // The readout is the real transport position (raw), so it matches REAPER's own time
    // display, and is unaffected by the calibration offset. The exception is Smooth
    // playhead while playing: then it follows the drawn estimate so it ticks with the
    // highway, and drops the milliseconds - the real value steps by a whole block and the
    // estimate can be a few ms off, so neither is worth showing at that precision. Stopped,
    // it is always the exact position, which is when the precision is actually used.
    juce::String timeStr = smoothingNow()
        ? juce::String::formatted ("%02d:%02d", (int) displayPlayTime / 60,
                                                (int) displayPlayTime % 60)
        : fmtTime (cachedPlayTime);
    const double endTime = audioProcessor.songEndTime;
    if (endTime > 0.0)
        timeStr += " / " + fmtTime (endTime);

    g.setColour (juce::Colours::white);
    g.setFont   (juce::Font (11.0f, juce::Font::bold));
    g.drawText  (timeStr, timeCol, juce::Justification::centredLeft, false);

    // ── Traffic light ────────────────────────────────────────────────────────
    auto lightCol = row.removeFromRight (70);

    // Score against the closest active note of ANY part: green if the singer
    // matches any harmony line currently sounding. Scoring uses the fractional
    // pitch (cents precision); `note` above keeps
    // driving the note display below. When octave wrapping is on, an out-of-range
    // pitch is mapped to its in-range pitch-class equivalent first, carrying the
    // sub-semitone offset across the wrap (scoringPitchFor).
    const float scoringPitch = scoringPitchFor (midiF, octaveWrap,
                                                audioProcessor.chartMinPitch,
                                                audioProcessor.chartMaxPitch,
                                                audioProcessor.getPitchClassCandidates());

    // Scan all active notes unconditionally (even when no audio is detected) so that
    // silence during any active note correctly scores as OFF (red), not --- (grey).
    bool  activeTalkie  = false;
    bool  activeRegular = false;
    float bestDiffCents = -1.0f;

    // Window the scan like drawNotesForPart instead of walking from the first note of the
    // song every frame: jump to the earliest note within kNoteLookback, then extend
    // backwards while the previous note is still sounding - the same non-overlap assumption
    // drawNotesForPart documents.
    const auto& chartNotes = audioProcessor.getChartNotes();
    auto scanIt = std::lower_bound (chartNotes.begin(), chartNotes.end(), t - kNoteLookback,
        [] (const NoteInfo& n, double v) { return n.startTime < v; });
    while (scanIt != chartNotes.begin())
    {
        const auto prev = std::prev (scanIt);
        if (prev->endTime <= t) break;
        scanIt = prev;
    }

    for (auto it = scanIt; it != chartNotes.end(); ++it)
    {
        const auto& n = *it;
        if (n.startTime > t + 0.1) break;
        if (n.startTime <= t && t < n.endTime)
        {
            if (n.isTalkie)
            {
                activeTalkie = true;
            }
            else
            {
                activeRegular = true;
                if (scoringPitch >= 0.0f)
                {
                    const float diff = std::abs (scoringPitch - (float) n.pitch) * 100.0f;
                    if (bestDiffCents < 0.0f || diff < bestDiffCents) bestDiffCents = diff;
                }
            }
        }
    }

    juce::Colour lightColour = juce::Colours::darkgrey;
    juce::String lightLabel  = "---";

    if (activeTalkie && !activeRegular)
    {
        // Talkie only: presence detection - any audible sound is a hit
        if (audioProcessor.audioAboveGate.load (std::memory_order_relaxed))
            { lightColour = juce::Colours::limegreen; lightLabel = "GREAT";  }
        else
            { lightColour = juce::Colours::red;       lightLabel = "MISS"; }
    }
    else if (activeRegular)
    {
        if (bestDiffCents >= 0.0f)
        {
            // GREAT within ± pitchTolCents of the note, CLOSE within twice that.
            const float tol = (float) pitchTolCents;
            if      (bestDiffCents <= tol)        { lightColour = juce::Colours::limegreen; lightLabel = "GREAT"; }
            else if (bestDiffCents <= 2.0f * tol) { lightColour = juce::Colours::yellow;    lightLabel = "CLOSE"; }
            else                                  { lightColour = juce::Colours::red;       lightLabel = "MISS";  }
        }
        else
        {
            // No pitch detected while a note is active → silent = miss
            lightColour = juce::Colours::red;
            lightLabel  = "MISS";
        }
    }
    else
    {
        // Percussion drives the light only when nothing sung is active - a sung note is
        // scored continuously and the singer is singing it. Only the two extremes exist for
        // a tap, so it reuses the vocal labels: GREAT or MISS, and "---" while a window is
        // still open. Latched results rather than live presence (unlike a talkie), because a
        // tap is over in a few ms and would otherwise never be readable.
        switch (rbperc::lightAt (audioProcessor.getChartPercussion(), percHits, t, lastIsPlaying))
        {
            case rbperc::Light::Hit:  lightColour = juce::Colours::limegreen; lightLabel = "GREAT"; break;
            case rbperc::Light::Miss: lightColour = juce::Colours::red;       lightLabel = "MISS";  break;
            case rbperc::Light::Pending:
            case rbperc::Light::None: break;
        }
    }

    const float r  = 12.0f;
    const float lx = lightCol.getCentreX() - r;
    const float ly = (float) lightCol.getY() + 4.0f;

    g.setColour (lightColour.darker (0.4f));
    g.fillEllipse (lx, ly, r * 2.0f, r * 2.0f);
    g.setColour (lightColour);
    g.fillEllipse (lx + 1.5f, ly + 1.5f, r * 2.0f - 3.0f, r * 2.0f - 3.0f);

    g.setColour (juce::Colours::lightgrey);
    g.setFont   (juce::Font (10.0f, juce::Font::bold));
    g.drawText  (lightLabel, lightCol.withTrimmedTop (30), juce::Justification::centred, false);

    // ── Octave-guard chip ────────────────────────────────────────────────────
    // Reads the *heard* sample, like everything else on this row, so it describes the
    // audio at the playhead rather than the newest hop analysed.
    //
    // The column is taken only when the guard is on, so with it off the row has no chip
    // column, and with it on the note name stays still as the chip comes and goes. The
    // number is shown because the rival strength tells the user whether the thresholds suit
    // their material; a bare flag would hide the near-misses that decide it.
    //
    // Two states, because a rival alone is common and mostly benign (glides and
    // strong-2nd-harmonic vowels raise one): "OCT? nn" in red is the confirmed decision,
    // matching what the highway marks and what Correct mode would move; dim "oct nn" is a
    // rival that was seen but did not persist, shown only as evidence.
    if (audioProcessor.octaveGuard.load (std::memory_order_relaxed) != 0)
    {
        auto octCol = row.removeFromRight (74);

        // The reading is latched in onFrame() and held for kOctChipHoldSec - see the
        // comment there. It outranks the "--" branch below, so a brief unvoiced hop mid-
        // phrase cannot blank a number that is still current enough to read.
        if (octChipVisible)
        {
            const bool doubt = heldOctDoubt;
            const int  pct   = juce::roundToInt (heldOctRatio * 100.0f);

            g.setColour (doubt ? kOctaveDoubtColour : juce::Colours::grey);
            g.setFont   (juce::Font (12.0f, juce::Font::bold));
            g.drawText  ((doubt ? "OCT? " : "oct ") + juce::String (pct),
                         octCol, juce::Justification::centred, false);
        }
        else if (octChipDashVisible)
        {
            // Voiced, guard on, but no rival peak was found at all. Blank would be
            // ambiguous with "guard off" and "not singing", and that ambiguity is what
            // made a missed flag need a conversation to diagnose: a number means the
            // threshold is the thing to adjust, "--" means no rival was located and
            // adjusting it would change nothing.
            g.setColour (juce::Colours::darkgrey);
            g.setFont   (juce::Font (12.0f, juce::Font::bold));
            g.drawText  ("oct --", octCol, juce::Justification::centred, false);
        }
    }

    // ── Note display ─────────────────────────────────────────────────────────
    if (note >= 0)
    {
        g.setColour (juce::Colours::limegreen);
        g.setFont   (juce::Font (26.0f, juce::Font::bold));
        g.drawText  (noteNameFor (note),
                     row.withHeight (38), juce::Justification::centred, false);

        g.setColour (juce::Colours::grey);
        g.setFont   (juce::Font (12.0f, juce::Font::bold));
        g.drawText  ("MIDI " + juce::String (note) + "   " + juce::String (hz, 1) + " Hz",
                     row.withTrimmedTop (38), juce::Justification::centred, false);
    }
    else
    {
        g.setColour (juce::Colours::darkgrey);
        g.setFont   (juce::Font (14.0f, juce::Font::bold));
        g.drawText  ("Waiting for audio...", row, juce::Justification::centred, false);
    }
}

// ─── Status bar ─────────────────────────────────────────────────────────────────
// Bottom strip: warns when the highway can't be drawn fast enough to keep up, so the
// user knows to lower the Frame cap or shrink the window. The fps/policy is also shown
// faintly when healthy.

void RBVocalSingAudioProcessorEditor::drawStatusBar (juce::Graphics& g,
                                                      juce::Rectangle<int> area)
{
    g.setColour (juce::Colour (0xff101018));
    g.fillRect  (area);
    g.setColour (juce::Colour (0xff222233));
    g.drawHorizontalLine (area.getY(), (float) area.getX(), (float) area.getRight());

    // Frames actually drawn per second, or "--" when nothing is asking for any: on a parked
    // transport the idle gate means no frames are wanted, so a number there would describe
    // nothing, and leaving the last busy second's figure up reads as a fault that isn't
    // there. One number is what a user needs - how badly is it lagging.
    const auto text = area.reduced (8, 0);
    juce::String fpsStr = fpsIdle ? juce::String ("--")
                                  : juce::String (juce::roundToInt (displayFps));

#if RB_PAINT_PROFILE
    // Profile builds get the whole accounting: drawn/wanted/ticks. The triple diagnoses a
    // stalling picture: 3/19/58 is 58 ticks, 19 frames requested and 3 drawn, so Windows is
    // withholding WM_PAINT; 4/4/4 means REAPER stopped dispatching to the editor and there
    // was never a frame to withhold; 50/50/60 means the plugin's own throttle is rejecting
    // frames. Shown unconditionally, since a healthy 60/60/60 confirms the measurement
    // itself is sound. Behind RB_PAINT_PROFILE rather than a Debug guard: Debug's
    // rasterizer is ~9x slower per pixel, so frame timing has to be measured in Release.
    // The fourth figure is how often the playback position moved (0 while stopped): below
    // "wanted", the audio buffer is what caps the picture, e.g. 12/12/43/12.
    if (! fpsIdle)
        fpsStr = juce::String (juce::roundToInt (displayFps))
               + "/" + juce::String (juce::roundToInt (requestedFps))
               + "/" + juce::String (juce::roundToInt (tickFps))
               + "/" + juce::String (juce::roundToInt (positionFps));
#endif
    g.setFont (juce::Font (12.0f, juce::Font::bold));
    g.setColour (juce::Colour (0xff556070));  // always faint
    // Reads "out/in", the two calibrations that actually shape the picture. The
    // live-mic/playback mode only matters when the output offset is non-zero (that is the
    // only thing it redirects), so it is appended then and left off rather than shown as
    // dead text. "(playing)" marks when the output offset is live: it is suppressed while
    // stopped, and the field would otherwise claim a shift that isn't being applied.
    const auto signed_ = [] (int ms) { return (ms > 0 ? "+" : "") + juce::String (ms); };
    juce::String calibStr = signed_ (latencyOffsetMs) + "/" + signed_ (inputOffsetMs) + " ms";
    if (latencyOffsetMs != 0)
    {
        calibStr += liveMicUsed() ? " live" : " playback";
        if (audioProcessor.reaperApi.isLoaded() && ! lastIsPlaying)
            calibStr += " (stopped)";
    }
    juce::String rateStr = juce::String (cachedPlayRate, 2);
    if (! audioProcessor.reaperApi.CSurf_OnPlayRateChange)
        rateStr += " [N/A]";

    juce::String status = fpsStr + " fps   |   REAPER priority: "
                              + (reaperPriority ? "on" : "off")
                              + "   |   renderer: " + (glContext.isAttached() ? "GPU" : "CPU")
                              + "   |   calib: " + calibStr
                              + "   |   rate: " + rateStr;

    // How far the drawn position runs ahead of what is heard. "auto" when it is being
    // compensated, "off" when measured but not applied (Compensate REAPER latency off), so
    // the number explains what Output calib would otherwise have to absorb. Kept after a
    // stop so it can be read; "--" until a pass has produced one.
    if (audioProcessor.reaperApi.isLoaded())
        status << "   |   lead: "
               << (leadFilter.hasValue() ? juce::String (juce::roundToInt (leadFilter.value() * 1000.0))
                                         : juce::String ("--"))
#if RB_PAINT_PROFILE
               // The newest accepted sample beside the median, to judge how noisy it is.
               << " (raw " << juce::String (juce::roundToInt (leadFilter.lastSample() * 1000.0)) << ")"
#endif
               << " ms" << (autoLeadOn ? " auto" : " off");

#if RB_PITCH_PROFILE
    // Audio-thread cost (see the profDetect* comment in PluginProcessor.h): cost of one
    // detectPitch call, processBlock's share of its deadline, and the achieved hop rate.
    // det × hops/1000 is the detector's own share of a core; load is the whole audio
    // thread including the host-rate front-end filters.
    status << "   |   det:"  << juce::String (audioProcessor.profDetectMs.load(), 3) << " ms"
           << "  load:"      << juce::String (audioProcessor.profBlockLoad.load() * 100.0, 2) << "%"
           << "  hops:"      << juce::String (displayHopsPerSec, 1) << "/s";
#endif

#if RB_PAINT_PROFILE
    // Per-section paint EMAs (see paint()), the drawHighway sub-split (bg/bar/txt/ov,
    // see drawHighway), and the window size, so each grid reading self-documents its
    // geometry ('S' cycles presets). May clip at small widths - diagnostics only.
    status << "   |   hw:"  << juce::String (profHighwayMs, 2)
           << " [bg:"       << juce::String (profHwBgMs, 2)
           << " bar:"       << juce::String (profHwBarsMs, 2)
           << " txt:"       << juce::String (profHwTextMs, 2)
           << " ov:"        << juce::String (profHwOvMs, 2) << "]"
           << " ly:"        << juce::String (profLyricsMs, 2)
           << " st:"        << juce::String (profStatsMs, 2)
           << " bar:"       << juce::String (profBarsMs, 2)
           << " tot:"       << juce::String (lastPaintSeconds * 1000.0, 2) << " ms"
           << "   |   "     << getWidth() << "x" << getHeight();
#endif

    g.drawText (status, text, juce::Justification::centredLeft, false);
}

// ─── Message bar ──────────────────────────────────────────────────────────────
// Chart status ("Loaded N notes from …") is shown here at all times. When
// frames are dropping the warning overrides the status message, and a transient
// flash (take-export feedback) overrides both while active.

void RBVocalSingAudioProcessorEditor::drawMessageBar (juce::Graphics& g,
                                                       juce::Rectangle<int> area)
{
    g.setColour (juce::Colour (0xff101018));
    g.fillRect  (area);
    g.setColour (juce::Colour (0xff222233));
    g.drawHorizontalLine (area.getY(), (float) area.getX(), (float) area.getRight());

    const auto text = area.reduced (8, 0);
    g.setFont (juce::Font (12.0f, juce::Font::bold));

    if (juce::Time::getMillisecondCounterHiRes() * 0.001 < flashUntil)
    {
        // Transient action feedback (take export). Outranks even the frame-skip
        // warning for its ~4 s - the result of an explicit click must not be hidden,
        // and chartStatus alone would be overwritten by the post-export chart reload.
        g.setColour (juce::Colour (0xffffb030));
        g.drawText (flashMessage, text, juce::Justification::centredLeft, true);
    }
    else if (frameWarnActive)
    {
        // Two faults, two remedies. "Paint too slow" is about what this plugin can manage,
        // so it quotes the achievable rate and the settings that reduce the plugin's own
        // cost. "Starved" is about frames going missing between requesting and drawing, so
        // it quotes the shortfall, and its advice depends on the renderer: switching to
        // OpenGL is no advice for someone already on it.
        //
        // Every figure comes from the latched warn* copies, not the live rates. The warning
        // is held for kFrameWarnHoldSec after the fault clears so it can actually be read,
        // and by then the live numbers have recovered and would contradict the message.
        juce::String msg;
        if (warnVerdict == rbperf::FrameVerdict::Starved)
        {
            msg = "[!] Redraws starved - only " + juce::String (juce::roundToInt (warnDelivered))
                + " of " + juce::String (juce::roundToInt (warnRequested))
                + " frames drawn; REAPER's UI thread is busy. ";
            msg += glContext.isAttached() ? "Try a smaller window or a lower Frame cap"
                                          : "Switch Renderer to OpenGL in Settings";
        }
        else
        {
            msg = "[!] Can't keep up (~" + juce::String ((int) std::lround (warnAchievable))
                + " fps) - ";
            msg += reaperPriority ? "shrink window or lower Frame cap"
                                  : "REAPER may lag; shrink window, lower Frame cap, or enable REAPER priority";
        }
        g.setColour (juce::Colour (0xffffb030));
        g.drawText (msg, text, juce::Justification::centredLeft, true);
    }
    else if (bufferHintActive)
    {
        // Advice, not a fault: nothing is broken, the host is reporting the position only
        // this often. Below the frame warning (a real fault outranks it) and above the chart
        // status. A calmer colour than the warning's amber for the same reason. Figures are
        // the latched copies, as with the warning. The block size is quoted because it is
        // the setting to change; it was never part of the decision.
        juce::String msg = "Highway limited to " + juce::String (juce::roundToInt (hintPositionFps))
                         + " fps by the audio buffer";
        if (hintBlockSize > 0)
            msg += " (" + juce::String (hintBlockSize) + " samples)";
        msg += " - lower the block size in REAPER's audio settings, or turn on Smooth playhead";
        g.setColour (juce::Colour (0xff7fa7c8));
        g.drawText (msg, text, juce::Justification::centredLeft, true);
    }
    else if (spectrogramState() == SpecState::Building)
    {
        // Progress, so the calm colour, and ranked below both warnings rather than sent
        // through the flash the stem sweep uses: the flash outranks the frame warning, and a
        // build runs during playback, where that warning is the one thing worth seeing.
        g.setColour (juce::Colour (0xff7fa7c8));
        g.drawText ("Building spectrogram... "
                        + juce::String (audioProcessor.spectrogram.percentReady()) + "%",
                    text, juce::Justification::centredLeft, true);
    }
    else if (checkReadout.isNotEmpty())
    {
        // The chart check on the notes under the cursor: below the warnings and the build
        // progress, above the chart status it stands in for while stopped on a note.
        g.setColour (juce::Colour (0xffc8d0dc));
        g.drawText (checkReadout, text, juce::Justification::centredLeft, true);
    }
    else
    {
        const auto& status = audioProcessor.chartStatus;
        if (status.isNotEmpty())
        {
            g.setColour (juce::Colour (0xff556070));
            g.drawText (status, text, juce::Justification::centredLeft, false);
        }
    }
}
