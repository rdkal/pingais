//
// BallTracker.cpp -- colour/contour ball detection implementation.
//
#include "BallTracker.hpp"

#include <vector>

#include <opencv2/imgproc.hpp>

namespace pingais {

BallTracker::BallTracker(const TrackerParams& params) : params_(params) {
    // Build the morphological structuring element exactly once. An elliptical
    // kernel matches the round ball better than a rectangular one.
    kernel_ = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5));
}

Detection BallTracker::process(const cv::Mat& frameBgr,
                               const HSVConfig& hsv,
                               cv::Mat& maskOut) {
    Detection det;
    if (frameBgr.empty())
        return det;

    // --- 1. Slight Gaussian blur ------------------------------------------
    // Smooths out PS3-Eye sensor noise so the colour mask does not flicker.
    // The kernel is forced odd (a Gaussian requirement) and kept small (5x5)
    // so it stays cheap on the Pi's ARM cores.
    const int k = params_.gaussianKernel | 1;
    cv::GaussianBlur(frameBgr, blurred_, cv::Size(k, k), 0.0);

    // --- 2. Convert to HSV ------------------------------------------------
    // Hue-based thresholding is far more robust to brightness changes than
    // working directly in BGR.
    cv::cvtColor(blurred_, hsv_, cv::COLOR_BGR2HSV);

    // --- 3. Threshold the orange ball -------------------------------------
    // The six bounds arrive locked-in from SharedState and may have just
    // been changed by a slider on the web dashboard.
    cv::inRange(hsv_,
                cv::Scalar(hsv.lowH,  hsv.lowS,  hsv.lowV),
                cv::Scalar(hsv.highH, hsv.highS, hsv.highV),
                mask_);

    // --- 4. Morphological clean-up ----------------------------------------
    // Erode then dilate (an "open") removes isolated speckles; the result is
    // a solid blob where the ball is and (mostly) black everywhere else.
    cv::erode (mask_, mask_, kernel_, cv::Point(-1, -1), params_.morphIterations);
    cv::dilate(mask_, mask_, kernel_, cv::Point(-1, -1), params_.morphIterations);

    mask_.copyTo(maskOut);   // hand the mask back for the debug window

    // --- 5. Find the largest contour --------------------------------------
    // Assumption: the ball is the dominant orange object in the overhead
    // view, so the biggest contour above the noise floor is the ball.
    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(mask_, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    if (contours.empty())
        return det;

    int    bestIdx  = -1;
    double bestArea = params_.minContourArea;   // ignore anything smaller
    for (int i = 0; i < static_cast<int>(contours.size()); ++i) {
        const double area = cv::contourArea(contours[i]);
        if (area > bestArea) {
            bestArea = area;
            bestIdx  = i;
        }
    }
    if (bestIdx < 0)
        return det;

    // --- 6. Centroid via image moments ------------------------------------
    // Moments give a sub-pixel centroid that is stable even when the blob is
    // slightly irregular -- much better than the bounding-box centre.
    const cv::Moments m = cv::moments(contours[bestIdx]);
    if (m.m00 <= 0.0)
        return det;

    det.found  = true;
    det.center = cv::Point2f(static_cast<float>(m.m10 / m.m00),
                             static_cast<float>(m.m01 / m.m00));
    det.area   = bestArea;

    cv::Point2f circleCenter;
    float       circleRadius = 0.f;
    cv::minEnclosingCircle(contours[bestIdx], circleCenter, circleRadius);
    det.radius = circleRadius;

    return det;
}

} // namespace pingais
