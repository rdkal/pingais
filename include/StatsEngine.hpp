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
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "BallTracker.hpp"
#include "SharedState.hpp"

namespace pingais {

// ---------------------------------------------------------------------------
// Session-wide aggregate ("all the plays today"), used for the end-of-day
// report that gets posted to Slack.
// ---------------------------------------------------------------------------
struct DayStats {
    std::string sessionStart;            // local time the tracker started
    double      sessionDurationSec = 0;  // active + dead time
    double      activeTimeSec      = 0;  // ball in play
    double      deadTimeSec        = 0;  // ball missing / idle
    int         rallies            = 0;  // distinct rallies played
    int         totalNetCrossings  = 0;  // sum of every rally's net crossings
    int         longestRally       = 0;  // most net crossings in a single rally
    int         totalBounces       = 0;  // bounces detected all session
    double      topSpeedMps        = 0;  // fastest ball speed seen
    double      topSpeedKmh        = 0;
    double      avgSpeedMps        = 0;  // mean ball speed while in play
};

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

    // Session-wide aggregate for the end-of-day Slack report. Finalises any
    // rally that is still in progress so the numbers are complete.
    DayStats dayStats() const;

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

    // --- Session-wide accumulators (feed DayStats) -------------------------
    std::string sessionStart_;              // local time the engine was created
    int    rallies_           = 0;          // completed rallies
    int    totalNetCrossings_ = 0;          // crossings across all completed rallies
    int    longestRally_      = 0;          // best completed rally
    double topSpeedMps_       = 0.0;        // fastest speed seen this session
    double speedSum_          = 0.0;        // running sum for the average
    long   speedSamples_      = 0;          // number of speed measurements taken
};

} // namespace pingais
