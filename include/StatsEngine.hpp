#pragma once
//
// StatsEngine.hpp
// -----------------------------------------------------------------------
// Turns a stream of per-frame ball detections into the higher-level match
// statistics the project cares about:
//
//   * Rally count   -- how many times the ball has crossed the net line
//   * Ball speed    -- m/s and km/h, from displacement over a 5-frame window
//   * Bounce events -- sharp "V-shape" reversals in the trajectory
//   * Active / dead time -- how long the ball has been visible vs missing
//
// The engine keeps its own short history of positions; the caller simply
// feeds it one Detection per frame.
//
#include <deque>
#include <vector>

#include <opencv2/core.hpp>

#include "BallTracker.hpp"
#include "SharedState.hpp"

namespace pingais {

// ---------------------------------------------------------------------------
// Calibration / behaviour constants. The two PLACEHOLDER fields must be
// measured for your own camera mount before speed readings are accurate.
// ---------------------------------------------------------------------------
struct StatsConfig {
    double fps               = 60.0;   // capture rate -- all timing is anchored to this
    double netY              = 0.0;    // y of the net line; set to frameHeight/2 at runtime

    // ---- PLACEHOLDERS: measure these for your overhead camera setup -------
    double tablePixelLength  = 600.0;  // TABLE_PIXEL_LENGTH  -- table length in pixels
    double realTableLengthM  = 2.74;   // REAL_TABLE_LENGTH_METERS -- regulation length

    int    speedFrameGap     = 5;      // compare current position against N frames ago
    double rallyResetSeconds = 2.0;    // ball missing longer than this -> rally is over
    int    trajectoryMax     = 64;     // number of points kept for the on-screen trail
    double bounceMinSpeedPx  = 2.5;    // min per-frame velocity for a reversal to count
    double bounceCooldownSec = 0.12;   // debounce window so one bounce is counted once
};

class StatsEngine {
public:
    explicit StatsEngine(const StatsConfig& cfg);

    // Call exactly once per processed frame, detected or not.
    void update(const Detection& det);

    // Net line position -- set once the first frame's height is known.
    void setNetY(double y) { cfg_.netY = y; }
    double netY() const    { return cfg_.netY; }

    // Stamp the measured loop throughput so it rides along in the snapshot.
    void setProcessingFps(double fps) { stats_.processingFps = fps; }

    // Current statistics, ready to be copied into SharedState.
    LiveStats snapshot() const { return stats_; }

    // Drawing helpers for the OpenCV display.
    const std::deque<cv::Point2f>&  trajectory() const { return trajectory_; }
    const std::vector<cv::Point2f>& bounces()    const { return bounces_; }

private:
    void updateRally(const cv::Point2f& center);
    void updateSpeed();
    void updateBounce();

    StatsConfig cfg_;
    LiveStats   stats_;

    std::deque<cv::Point2f>  trajectory_;   // recent positions, for the on-screen trail
    std::deque<cv::Point2f>  posHistory_;   // recent positions, for speed + bounce maths
    std::vector<cv::Point2f> bounces_;      // every bounce coordinate -- the heatmap data

    bool   hasPrevY_          = false;
    double prevY_             = 0.0;
    int    lostFrames_        = 0;
    double sinceLastBounceSec_ = 1e9;       // large -> first bounce is never debounced out
};

} // namespace pingais
