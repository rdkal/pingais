//
// StatsEngine.cpp -- rally / speed / bounce / time statistics implementation.
//
#include "StatsEngine.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <iostream>

namespace pingais {

StatsEngine::StatsEngine(const StatsConfig& cfg) : cfg_(cfg) {
    // Stamp the session start time so the end-of-day report can show it.
    const std::time_t now = std::time(nullptr);
    char buf[32] = {0};
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    sessionStart_ = buf;
}

void StatsEngine::update(const Detection& det) {
    // Every frame represents a fixed slice of time. All timing in this
    // project is anchored to the constant capture rate (60 FPS) exactly as
    // the speed calculation is, which keeps the numbers self-consistent.
    const double dt = 1.0 / cfg_.fps;

    stats_.ballDetected = det.found;
    sinceLastBounceSec_ += dt;

    if (det.found) {
        // ---- Active time --------------------------------------------------
        stats_.activeTimeSec += dt;
        stats_.ballX = det.center.x;
        stats_.ballY = det.center.y;

        // ---- Maintain the on-screen trajectory trail ---------------------
        trajectory_.push_back(det.center);
        while (static_cast<int>(trajectory_.size()) > cfg_.trajectoryMax)
            trajectory_.pop_front();

        // ---- Maintain the short position history for speed + bounce ------
        posHistory_.push_back(det.center);
        while (static_cast<int>(posHistory_.size()) > cfg_.speedFrameGap + 2)
            posHistory_.pop_front();

        updateRally(det.center);
        updateSpeed();
        updateBounce();

        lostFrames_ = 0;
    } else {
        // ---- Dead time ----------------------------------------------------
        stats_.deadTimeSec += dt;
        stats_.speedMps = 0.0;
        stats_.speedKmh = 0.0;
        ++lostFrames_;

        // The ball has been missing too long -- the rally is over, so fold it
        // into the session totals, reset the count, and clear the history
        // that fed the speed / bounce maths.
        if (lostFrames_ > static_cast<int>(cfg_.rallyResetSeconds * cfg_.fps)) {
            if (stats_.rallyCount > 0) {
                ++rallies_;
                totalNetCrossings_ += stats_.rallyCount;
                longestRally_ = std::max(longestRally_, stats_.rallyCount);
                std::cout << "[RALLY] ball lost > " << cfg_.rallyResetSeconds
                          << "s -- rally ended (" << stats_.rallyCount
                          << " crossings)\n";
            }
            stats_.rallyCount = 0;
            hasPrevY_         = false;
            trajectory_.clear();
            posHistory_.clear();
        }
    }

    // Mirror the latest bounce into the snapshot for the API / HUD.
    stats_.bounceCount = static_cast<int>(bounces_.size());
    if (!bounces_.empty()) {
        stats_.lastBounceX = bounces_.back().x;
        stats_.lastBounceY = bounces_.back().y;
    }
}

// ---------------------------------------------------------------------------
// Rally count: the net is a horizontal line across the middle of the frame.
// Each time the ball's y-coordinate crosses that line (in either direction)
// the ball has gone "over the net", so the rally counter ticks up.
// ---------------------------------------------------------------------------
void StatsEngine::updateRally(const cv::Point2f& center) {
    const double y = center.y;

    if (hasPrevY_) {
        const bool crossedDown = prevY_ <  cfg_.netY && y >= cfg_.netY;
        const bool crossedUp   = prevY_ >  cfg_.netY && y <= cfg_.netY;
        if (crossedDown || crossedUp) {
            ++stats_.rallyCount;
            std::cout << "[RALLY] ball over the net -- count = "
                      << stats_.rallyCount << '\n';
        }
    }

    prevY_    = y;
    hasPrevY_ = true;
}

// ---------------------------------------------------------------------------
// Ball speed: Euclidean pixel distance between the position N frames ago and
// the current position, converted to metres via the table-length calibration
// and divided by the elapsed time (N frames / 60 FPS).
// ---------------------------------------------------------------------------
void StatsEngine::updateSpeed() {
    const int gap = cfg_.speedFrameGap;
    if (static_cast<int>(posHistory_.size()) <= gap)
        return;   // not enough history yet

    const cv::Point2f current = posHistory_.back();
    const cv::Point2f past    = posHistory_[posHistory_.size() - 1 - gap];

    const double distancePx     = cv::norm(current - past);
    const double metresPerPixel = cfg_.realTableLengthM / cfg_.tablePixelLength;
    const double distanceM      = distancePx * metresPerPixel;
    const double elapsedSec     = static_cast<double>(gap) / cfg_.fps;

    stats_.speedMps = distanceM / elapsedSec;
    stats_.speedKmh = stats_.speedMps * 3.6;

    // Feed the session-wide top-speed and average-speed accumulators.
    topSpeedMps_ = std::max(topSpeedMps_, stats_.speedMps);
    speedSum_   += stats_.speedMps;
    ++speedSamples_;
}

// ---------------------------------------------------------------------------
// Build the session aggregate. Any rally still in progress is finalised into
// the totals here, so the report is correct even mid-rally at shutdown.
// ---------------------------------------------------------------------------
DayStats StatsEngine::dayStats() const {
    const int liveRally = stats_.rallyCount;   // possibly an in-progress rally

    DayStats d;
    d.sessionStart       = sessionStart_;
    d.activeTimeSec      = stats_.activeTimeSec;
    d.deadTimeSec        = stats_.deadTimeSec;
    d.sessionDurationSec = stats_.activeTimeSec + stats_.deadTimeSec;
    d.rallies            = rallies_ + (liveRally > 0 ? 1 : 0);
    d.totalNetCrossings  = totalNetCrossings_ + liveRally;
    d.longestRally       = std::max(longestRally_, liveRally);
    d.totalBounces       = static_cast<int>(bounces_.size());
    d.topSpeedMps        = topSpeedMps_;
    d.topSpeedKmh        = topSpeedMps_ * 3.6;
    d.avgSpeedMps        = speedSamples_ > 0
                               ? speedSum_ / static_cast<double>(speedSamples_)
                               : 0.0;
    return d;
}

// ---------------------------------------------------------------------------
// Bounce detection: a bounce (off the table or a paddle) shows up in the
// trajectory as a sharp "V" -- the velocity reverses sign along x or y.
// We look at three consecutive positions, compute the two velocity vectors,
// and flag a bounce when either axis flips direction with enough speed.
// A short cooldown stops a single physical bounce being counted repeatedly.
// ---------------------------------------------------------------------------
void StatsEngine::updateBounce() {
    if (posHistory_.size() < 3)
        return;

    const std::size_t n = posHistory_.size();
    const cv::Point2f p0 = posHistory_[n - 3];
    const cv::Point2f p1 = posHistory_[n - 2];
    const cv::Point2f p2 = posHistory_[n - 1];

    const cv::Point2f velBefore = p1 - p0;   // velocity entering the apex
    const cv::Point2f velAfter  = p2 - p1;   // velocity leaving the apex

    // True when `a` and `b` point in opposite directions and both are fast
    // enough to be a real reversal rather than tracking jitter.
    const double thr = cfg_.bounceMinSpeedPx;
    auto reversed = [thr](float a, float b) {
        return (a >  thr && b < -thr) || (a < -thr && b >  thr);
    };

    const bool reversedX = reversed(velBefore.x, velAfter.x);
    const bool reversedY = reversed(velBefore.y, velAfter.y);

    if ((reversedX || reversedY) && sinceLastBounceSec_ > cfg_.bounceCooldownSec) {
        bounces_.push_back(p1);          // the apex of the "V" is the bounce point
        sinceLastBounceSec_ = 0.0;
        std::cout << "[BOUNCE] at (" << p1.x << ", " << p1.y
                  << ")  total = " << bounces_.size() << '\n';
    }
}

} // namespace pingais
