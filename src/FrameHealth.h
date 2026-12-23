#pragma once
#include <algorithm>
#include <cmath>

// Frame health - is the editor getting the frames it asks for, and if not, why?
//
// onFrame() measures the four rates below over a ~1 s window and calls classifyFrames()
// once per window; drawStatusBar and drawMessageBar present the result.
//
// Two faults make the picture fall behind, they need opposite advice, and only measurement
// at the point of delivery tells them apart:
//
//   PaintTooSlow - paint() cannot fit in the frame budget. Every requested frame arrives;
//                  there are just not many of them. Shrink the window, lower the Frame
//                  cap, enable REAPER priority.
//   Starved      - paint() is fast but requested frames never arrive. JUCE defers editor
//                  repaints to Windows' WM_PAINT, which is only delivered when the host's
//                  message queue is empty; a busy REAPER UI thread can starve it
//                  indefinitely.
//
// A low tick rate on its own is not a fault: the forced redraw in onFrame() turns every
// tick into a frame on screen, so the tick rate does not predict a bad picture.

namespace rbperf
{

// A shortfall against the Frame cap this large counts as "paint cannot keep up". Carried
// over unchanged from the original modelled test so that warning behaves as it always has.
constexpr double kSlowFactor = 1.15;

// Below this share of the requested frames, they are not arriving. Generous on purpose: it
// catches a stall of several-to-one, not ordinary jitter.
constexpr double kDeliveryRatio = 0.6;

// The delivery test needs a meaningful denominator. Idle-repaint gating means a parked
// transport legitimately asks for almost nothing, and two frames out of three at that rate
// is measurement quantisation rather than a fault.
constexpr double kMinRequestedFps = 10.0;

struct FrameStats
{
    double capFps        = 60.0;  // the Frame cap (60 when uncapped) - the rate asked for
    double achievableFps = 60.0;  // best rate paint() and the REAPER-priority budget allow
    double requestedFps  = 0.0;   // measured repaint() calls/s - frames the idle gate wanted
    double deliveredFps  = 0.0;   // measured paint() calls/s - frames that reached the screen
    // Measured onFrame() calls/s. Not a fault signal on its own: it shows whether anything
    // has been measured yet, and the profile build's drawn/wanted/ticks readout needs it.
    double tickFps       = 0.0;
};

enum class FrameVerdict { Healthy, PaintTooSlow, Starved };

inline FrameVerdict classifyFrames (const FrameStats& s) noexcept
{
    // No completed measurement window yet. A genuinely zero tick rate means the editor is
    // not running at all, in which case it cannot paint a warning about it either.
    if (s.tickFps <= 0.0)
        return FrameVerdict::Healthy;

    // Checked first: when paint is the bottleneck it is also the thing to fix, and the
    // delivery shortfall it causes is a symptom rather than a second fault.
    if (s.achievableFps < s.capFps / kSlowFactor)
        return FrameVerdict::PaintTooSlow;

    if (s.requestedFps < kMinRequestedFps)
        return FrameVerdict::Healthy;

    if (s.deliveredFps < kDeliveryRatio * s.requestedFps)
        return FrameVerdict::Starved;

    return FrameVerdict::Healthy;
}

// ── Large audio buffer ────────────────────────────────────────────────────────────────
//
// A fault upstream of everything classifyFrames looks at. While playing, the highway only
// moves when the playback position changes, and the host reports a new position once per
// audio block. So the frame rate can never exceed the block rate: a 4096-sample buffer at
// 48 kHz gives ~12 fps however fast the machine is. classifyFrames stays silent through it,
// correctly - every requested frame is drawn, there are just only 12 to request.
//
// The rate is measured, not computed from the block size: the size a host passes is a
// maximum, and REAPER's anticipative FX processing can deliver blocks in bursts whatever
// the device buffer is. The block size is only quoted to the user, as the thing to change.

// Same margin as the delivery test: catch a stall of several-to-one, not ordinary jitter.
constexpr double kPositionRatio = kDeliveryRatio;

// Consecutive ~1 s windows the shortfall must last. A seek, a project load or a brief stall
// can drop one window on any rig, and the hint is advice, not an alarm.
constexpr int kBufferLimitWindows = 3;

// Tolerance when quantising the Frame cap to the refresh rate, for a refresh measured from
// a jittery clock: 60.3 Hz against a 60 fps cap must count as one refresh per frame, not two.
constexpr double kRefreshSlack = 0.1;

// The frame rate the Frame cap can actually deliver on this display. VBlank drives the
// frame loop, so an accepted frame interval is a whole number of refreshes: a 60 fps cap on
// a 144 Hz panel gives 144 / 3 = 48. refreshFps is the measured tick rate; 0 means not
// measured yet.
inline double deliverableFps (double capFps, bool uncapped, double refreshFps) noexcept
{
    if (refreshFps <= 0.0) return uncapped ? 0.0 : capFps;
    if (uncapped || capFps <= 0.0) return refreshFps;

    const double refreshesPerFrame = std::ceil (refreshFps * (1.0 - kRefreshSlack) / capFps);
    return refreshFps / std::max (1.0, refreshesPerFrame);
}

// One window's verdict: is the playback position changing too rarely for the picture to
// reach the frame rate the user could otherwise have? A position that did not move at all
// says nothing (paused, stalled, or not measured) and never counts as a large buffer.
inline bool positionLimited (double positionFps, double targetFps) noexcept
{
    if (positionFps <= 0.0 || targetFps <= 0.0) return false;
    return positionFps < kPositionRatio * targetFps;
}

// Turns per-window verdicts into "show the hint": only after kBufferLimitWindows in a row.
// Any good window, or any window that cannot be judged, starts the count again.
struct BufferLimitStreak
{
    int windows = 0;

    bool update (bool limited) noexcept
    {
        windows = limited ? windows + 1 : 0;
        return windows >= kBufferLimitWindows;
    }
};

} // namespace rbperf
