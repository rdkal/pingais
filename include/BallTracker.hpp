#pragma once
//
// BallTracker.hpp
// -----------------------------------------------------------------------
// Pure colour/contour ball detection -- no deep learning, no YOLO.
// Given one BGR frame and a set of HSV bounds it returns the centroid of
// the largest orange blob. Designed to be cheap enough to keep a
// Raspberry Pi 4 comfortably above 60 FPS at 640x480.
//
#include <opencv2/core.hpp>

#include "SharedState.hpp"

namespace pingais {

// Result of detecting the ball in a single frame.
struct Detection {
    bool        found  = false;
    cv::Point2f center{0.f, 0.f};   // centroid in full-frame pixel coordinates
    float       radius = 0.f;       // radius of the min-enclosing circle
    double      area   = 0.0;       // contour area in pixels
};

// Tunable parameters for the detection pipeline.
struct TrackerParams {
    int    gaussianKernel  = 5;     // odd kernel size for the noise-suppression blur
    int    morphIterations = 2;     // erode/dilate passes used to clean the mask
    double minContourArea  = 60.0;  // contours smaller than this are treated as noise
};

// ---------------------------------------------------------------------------
// Stateless detector apart from a handful of scratch buffers that are
// allocated once and reused. Reusing buffers avoids a malloc/free storm
// every frame, which matters on the Pi's memory-bandwidth-limited cores.
// ---------------------------------------------------------------------------
class BallTracker {
public:
    explicit BallTracker(const TrackerParams& params = {});

    // Detects the ball in `frameBgr`. The intermediate binary mask is written
    // to `maskOut` so the caller can display it in the debug window.
    Detection process(const cv::Mat& frameBgr,
                       const HSVConfig& hsv,
                       cv::Mat& maskOut);

private:
    TrackerParams params_;

    // Pre-allocated scratch buffers (see class comment).
    cv::Mat blurred_;
    cv::Mat hsv_;
    cv::Mat mask_;
    cv::Mat kernel_;   // morphological structuring element, built once
};

} // namespace pingais
