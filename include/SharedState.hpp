#pragma once
//
// SharedState.hpp
// -----------------------------------------------------------------------
// The single point of contact between the two threads in this program:
//
//   * the OpenCV processing loop  -- reads HSV bounds, writes statistics
//   * the cpp-httplib web server  -- writes HSV bounds, reads statistics
//
// Every field that crosses the thread boundary lives here and is guarded
// by one std::mutex. Access is intentionally coarse-grained: the data is
// tiny (a few dozen scalars) so a single lock held for a few microseconds
// per frame / per request has zero measurable impact on the 60 FPS loop,
// while keeping the reasoning about correctness trivial.
//
#include <mutex>

namespace pingais {

// ---------------------------------------------------------------------------
// Six HSV bounds fed straight into cv::inRange() to isolate the orange ball.
// Defaults are a sensible starting point for a bright orange ball under
// typical indoor lighting -- fine-tune them live from the web dashboard.
// ---------------------------------------------------------------------------
struct HSVConfig {
    int lowH  = 5;     // OpenCV hue is 0-179; orange sits low on the wheel
    int lowS  = 120;
    int lowV  = 90;
    int highH = 24;
    int highS = 255;
    int highV = 255;
};

// ---------------------------------------------------------------------------
// A flat snapshot of everything the dashboard and the on-frame HUD display.
// Plain values only, so it can be copied cheaply in and out of the lock.
// ---------------------------------------------------------------------------
struct LiveStats {
    bool   ballDetected  = false;
    double ballX         = 0.0;   // centroid, full-frame pixel coordinates
    double ballY         = 0.0;
    int    rallyCount    = 0;     // net crossings in the current rally
    int    bounceCount   = 0;     // bounces detected this session
    double lastBounceX   = 0.0;
    double lastBounceY   = 0.0;
    double speedMps      = 0.0;
    double speedKmh      = 0.0;
    double activeTimeSec = 0.0;   // wall time the ball has been visible
    double deadTimeSec   = 0.0;   // wall time the ball has been missing
    double processingFps = 0.0;   // measured throughput of the OpenCV loop
};

// ---------------------------------------------------------------------------
// Thread-safe owner of the shared HSV config and live statistics.
// All access goes through the accessors below -- there is no way to touch
// the data without taking the lock, which makes data races impossible.
// ---------------------------------------------------------------------------
class SharedState {
public:
    // --- HSV bounds --------------------------------------------------------
    HSVConfig hsv() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return hsv_;
    }
    void setHsv(const HSVConfig& cfg) {
        std::lock_guard<std::mutex> lock(mutex_);
        hsv_ = cfg;
    }

    // --- Live statistics ---------------------------------------------------
    LiveStats stats() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return stats_;
    }
    void setStats(const LiveStats& s) {
        std::lock_guard<std::mutex> lock(mutex_);
        stats_ = s;
    }

private:
    mutable std::mutex mutex_;   // mutable: const getters still need to lock
    HSVConfig hsv_;
    LiveStats stats_;
};

} // namespace pingais
