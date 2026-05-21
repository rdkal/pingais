//
// main.cpp
// =========================================================================
// Ping Pong Tracking System -- Raspberry Pi 4 + overhead PS3 Eye camera.
//
// Pipeline (one high-speed thread):
//     capture -> blur -> HSV -> colour mask -> largest contour ->
//     centroid -> statistics -> HUD overlay -> display
//
// In parallel (a second thread):
//     a cpp-httplib web server hosting a live calibration + stats dashboard.
//
// Strictly traditional computer vision -- no deep learning, no YOLO -- so it
// stays fast on the Pi's ARM cores. See the per-module headers for detail.
// =========================================================================
//
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

#include <opencv2/opencv.hpp>

#include "BallTracker.hpp"
#include "SharedState.hpp"
#include "SlackNotifier.hpp"
#include "StatsEngine.hpp"
#include "WebServer.hpp"

using namespace pingais;

namespace {

// ===================== BUILD-TIME CONFIGURATION =========================
// Flip USE_WEBCAM to true to switch from the test video file to a live
// camera -- the capture is opened with cv::VideoCapture(WEBCAM_INDEX).
constexpr bool        USE_WEBCAM   = false;
constexpr int         WEBCAM_INDEX = 0;            // cv::VideoCapture(0)
const std::string     VIDEO_PATH   = "test_video.mp4";

constexpr double      CAPTURE_FPS  = 60.0;         // PS3 Eye / source frame rate
constexpr int         WEB_PORT     = 8080;

// --- Calibration placeholders -- MEASURE THESE FOR YOUR OWN SETUP --------
// TABLE_PIXEL_LENGTH: how many pixels the 2.74 m table spans in the overhead
// view. REAL_TABLE_LENGTH_METERS: the regulation table length. Together they
// convert pixel displacement into real-world metres for the speed readout.
constexpr double      TABLE_PIXEL_LENGTH        = 600.0;
constexpr double      REAL_TABLE_LENGTH_METERS  = 2.74;
// =========================================================================

// Cleared by the signal handler so the main loop exits cleanly. Both SIGINT
// (Ctrl+C) and SIGTERM (what `systemctl stop` sends) are caught, so the
// end-of-day report is still generated when the service is stopped.
std::atomic<bool> g_running{true};
void handleSignal(int) { g_running = false; }

// Round a floating-point point to an integer pixel for OpenCV drawing.
inline cv::Point toPixel(const cv::Point2f& p) {
    return cv::Point(cvRound(p.x), cvRound(p.y));
}

// Format a duration in seconds as a compact "1h 02m 03s" / "2m 03s" string.
std::string formatDuration(double seconds) {
    long total = static_cast<long>(seconds);
    const long h = total / 3600; total %= 3600;
    const long m = total / 60;   total %= 60;
    char buf[40];
    if (h > 0)
        std::snprintf(buf, sizeof(buf), "%ldh %02ldm %02lds", h, m, total);
    else
        std::snprintf(buf, sizeof(buf), "%ldm %02lds", m, total);
    return buf;
}

// Render the session aggregate as a human-readable end-of-day report.
std::string buildDayReport(const DayStats& d) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(2);
    os << "Ping Pong Tracker -- End of Day Report\n"
       << "Session started : " << d.sessionStart << "\n"
       << "Session duration: " << formatDuration(d.sessionDurationSec) << "\n"
       << "----------------------------------------\n"
       << "Rallies played    : " << d.rallies << "\n"
       << "Net crossings     : " << d.totalNetCrossings << "\n"
       << "Longest rally     : " << d.longestRally << " crossings\n"
       << "Total bounces     : " << d.totalBounces << "\n"
       << "Top ball speed    : " << d.topSpeedMps << " m/s ("
                                 << d.topSpeedKmh << " km/h)\n"
       << "Average ball speed: " << d.avgSpeedMps << " m/s\n"
       << "Ball in play      : " << formatDuration(d.activeTimeSec) << "\n"
       << "Idle / dead time  : " << formatDuration(d.deadTimeSec) << "\n";
    return os.str();
}

// How the capture source was resolved (see resolveSource()).
struct CaptureSource {
    bool        isWebcam = false;
    int         index    = 0;
    std::string path;
};

// Resolve where frames come from. Precedence, highest first:
//   1. argv[1]                    -- a video path, or "webcam" / a cam index
//   2. the PINGAIS_SOURCE env var -- same accepted values; lets the systemd
//                                    service pick the source without a rebuild
//   3. the USE_WEBCAM / VIDEO_PATH compile-time defaults
CaptureSource resolveSource(int argc, char** argv) {
    std::string spec;
    if (argc > 1) {
        spec = argv[1];
    } else if (const char* env = std::getenv("PINGAIS_SOURCE")) {
        spec = env;
    } else {
        spec = USE_WEBCAM ? std::string("webcam") : VIDEO_PATH;
    }

    const bool allDigits = !spec.empty() &&
        spec.find_first_not_of("0123456789") == std::string::npos;

    CaptureSource src;
    if (spec == "webcam" || spec == "cam" || allDigits) {
        src.isWebcam = true;
        src.index    = allDigits ? std::stoi(spec) : WEBCAM_INDEX;
    } else {
        src.path = spec;
    }
    return src;
}

// Interpret an environment variable as a boolean flag.
bool envFlag(const char* name) {
    const char* v = std::getenv(name);
    if (v == nullptr)
        return false;
    const std::string s(v);
    return s == "1" || s == "true" || s == "TRUE" || s == "yes" || s == "on";
}

} // namespace

int main(int argc, char** argv) {
    // Catch both Ctrl+C and `systemctl stop` so shutdown is always graceful
    // and the end-of-day report still runs.
    std::signal(SIGINT,  handleSignal);
    std::signal(SIGTERM, handleSignal);

    // Headless mode (no OpenCV windows) is intended for a deployed, monitor-
    // less Pi -- interact with it through the web dashboard instead.
    const bool headless = envFlag("PINGAIS_HEADLESS");

    // --- Open the capture source ------------------------------------------
    const CaptureSource source = resolveSource(argc, argv);
    cv::VideoCapture cap;
    if (source.isWebcam) {
        cap.open(source.index);
        // Ask the PS3 Eye for the high-frame-rate mode this project relies on.
        cap.set(cv::CAP_PROP_FRAME_WIDTH,  640);
        cap.set(cv::CAP_PROP_FRAME_HEIGHT, 480);
        cap.set(cv::CAP_PROP_FPS,          CAPTURE_FPS);
        std::cout << "[main] capture source: webcam index " << source.index << '\n';
    } else {
        cap.open(source.path);
        std::cout << "[main] capture source: file \"" << source.path << "\"\n";
    }

    if (!cap.isOpened()) {
        std::cerr << "[main] ERROR: could not open the capture source.\n"
                  << "       Pass a video path as argv[1], set PINGAIS_SOURCE "
                     "(a path or \"webcam\"),\n"
                  << "       or place \"" << VIDEO_PATH
                  << "\" in the working directory.\n";
        return 1;
    }
    std::cout << "[main] display mode: "
              << (headless ? "headless (web dashboard only)" : "windowed")
              << '\n';

    // --- Shared state + module set-up -------------------------------------
    SharedState shared;   // HSV defaults are already tuned for an orange ball

    StatsConfig statsCfg;
    statsCfg.fps              = CAPTURE_FPS;
    statsCfg.tablePixelLength = TABLE_PIXEL_LENGTH;
    statsCfg.realTableLengthM = REAL_TABLE_LENGTH_METERS;

    BallTracker tracker;          // default detection parameters
    StatsEngine engine(statsCfg); // netY is set once the first frame arrives

    // --- Slack end-of-day reporting ---------------------------------------
    // The webhook URL is read from the SLACK_WEBHOOK_URL environment variable.
    // If it is unset, Slack is disabled and the report only prints to stdout.
    const char* const hookEnv = std::getenv("SLACK_WEBHOOK_URL");
    SlackNotifier slack(hookEnv ? std::string(hookEnv) : std::string());
    if (slack.enabled())
        std::cout << "[slack] enabled -- an end-of-day report will be posted "
                     "to Slack on shutdown.\n";
    else
        std::cout << "[slack] disabled (SLACK_WEBHOOK_URL not set) -- the "
                     "report will print to the terminal only.\n";

    // --- Start the web server on its own thread ---------------------------
    WebServer web(shared, WEB_PORT);
    web.start();

    // --- OpenCV display windows (skipped in headless mode) ----------------
    const std::string kRawWindow  = "Ping Pong Tracker - Feed";
    const std::string kMaskWindow = "Ping Pong Tracker - HSV Mask";
    if (!headless) {
        cv::namedWindow(kRawWindow,  cv::WINDOW_AUTOSIZE);
        cv::namedWindow(kMaskWindow, cv::WINDOW_AUTOSIZE);
    }

    if (headless)
        std::cout << "[main] processing started -- stop with Ctrl+C or "
                     "`systemctl stop pingais`.\n";
    else
        std::cout << "[main] processing started -- 'q'/ESC quits, 'r' sends "
                     "a report now.\n";

    // Builds the end-of-day report, prints it, and (if configured) queues it
    // for delivery to Slack. Used both on demand ('r') and at shutdown.
    auto sendDayReport = [&](const char* reason) {
        const DayStats   day    = engine.dayStats();
        const std::string report = buildDayReport(day);
        std::cout << "\n========== " << reason << " ==========\n"
                  << report
                  << "=======================================\n";
        if (slack.enabled()) {
            slack.send(report);
            std::cout << "[slack] report queued for delivery.\n";
        }
    };

    cv::Mat frame;
    cv::Mat mask;
    bool    netInitialised = false;
    long    frameIndex     = 0;
    double  smoothedFps    = CAPTURE_FPS;
    auto    lastTick       = std::chrono::steady_clock::now();

    // ===================== MAIN PROCESSING LOOP ==========================
    while (g_running) {
        cap >> frame;
        if (frame.empty()) {
            std::cout << "[main] end of stream reached.\n";
            break;
        }

        // The net is a horizontal line across the middle of the Y-axis;
        // fix it once we know the frame height.
        if (!netInitialised) {
            engine.setNetY(frame.rows / 2.0);
            netInitialised = true;
        }

        // --- Measure real loop throughput (EMA-smoothed) ------------------
        const auto now = std::chrono::steady_clock::now();
        const double dt =
            std::chrono::duration<double>(now - lastTick).count();
        lastTick = now;
        if (dt > 0.0)
            smoothedFps = 0.9 * smoothedFps + 0.1 * (1.0 / dt);

        // --- Detect the ball ----------------------------------------------
        // HSV bounds are pulled fresh every frame so calibration slider
        // changes from the web dashboard take effect immediately.
        const HSVConfig hsv = shared.hsv();
        const Detection det = tracker.process(frame, hsv, mask);

        // --- Update statistics --------------------------------------------
        engine.update(det);
        engine.setProcessingFps(smoothedFps);

        // Publish the latest numbers for the web server to serve.
        const LiveStats stats = engine.snapshot();
        shared.setStats(stats);

        // --- Periodic terminal report -------------------------------------
        // Printed every 30 frames. In a deployed service this is captured by
        // journald, so `journalctl -u pingais -f` shows live statistics.
        if (++frameIndex % 30 == 0) {
            std::printf("[STATS] rally=%-3d  speed=%6.2f m/s (%6.1f km/h)  "
                        "bounces=%-3d  active=%6.1fs  dead=%6.1fs  fps=%5.1f\n",
                        stats.rallyCount, stats.speedMps, stats.speedKmh,
                        stats.bounceCount, stats.activeTimeSec,
                        stats.deadTimeSec, smoothedFps);
            std::fflush(stdout);
        }

        // Headless mode: nothing to draw or display -- skip the entire OpenCV
        // GUI path, which is also a useful CPU saving on a deployed Pi.
        if (headless)
            continue;

        // --- Draw overlays directly on the raw feed -----------------------
        // Net line.
        cv::line(frame,
                 cv::Point(0, static_cast<int>(engine.netY())),
                 cv::Point(frame.cols, static_cast<int>(engine.netY())),
                 cv::Scalar(60, 60, 255), 2);

        // Trajectory trail -- older points fade from red towards green.
        const auto& trail = engine.trajectory();
        for (std::size_t i = 1; i < trail.size(); ++i) {
            const double age = static_cast<double>(i) / trail.size();
            cv::line(frame, toPixel(trail[i - 1]), toPixel(trail[i]),
                     cv::Scalar(0, 255 * age, 255 * (1.0 - age)), 2);
        }

        // Bounce "heatmap" -- every detected bounce marked in place.
        for (const auto& b : engine.bounces())
            cv::circle(frame, toPixel(b), 7, cv::Scalar(0, 0, 255), cv::FILLED);

        // The ball itself.
        if (det.found) {
            cv::circle(frame, toPixel(det.center),
                       std::max(4, static_cast<int>(det.radius)),
                       cv::Scalar(0, 255, 255), 2);
            cv::circle(frame, toPixel(det.center), 3,
                       cv::Scalar(255, 255, 255), cv::FILLED);
        }

        // HUD: rally count and speed, as requested, plus a couple of extras.
        char hud[96];
        cv::putText(frame, "Rally: " + std::to_string(stats.rallyCount),
                    cv::Point(14, 34), cv::FONT_HERSHEY_SIMPLEX, 0.9,
                    cv::Scalar(0, 255, 0), 2);
        std::snprintf(hud, sizeof(hud), "Speed: %.2f m/s  (%.1f km/h)",
                      stats.speedMps, stats.speedKmh);
        cv::putText(frame, hud, cv::Point(14, 66),
                    cv::FONT_HERSHEY_SIMPLEX, 0.7, cv::Scalar(0, 255, 255), 2);
        std::snprintf(hud, sizeof(hud), "Bounces: %d   FPS: %.1f",
                      stats.bounceCount, smoothedFps);
        cv::putText(frame, hud, cv::Point(14, 94),
                    cv::FONT_HERSHEY_SIMPLEX, 0.6, cv::Scalar(255, 255, 255), 2);
        if (!det.found)
            cv::putText(frame, "BALL LOST", cv::Point(14, 122),
                        cv::FONT_HERSHEY_SIMPLEX, 0.7, cv::Scalar(0, 0, 255), 2);

        // --- Show both windows --------------------------------------------
        cv::imshow(kRawWindow,  frame);
        cv::imshow(kMaskWindow, mask);

        // --- Handle keyboard ----------------------------------------------
        const int key = cv::waitKey(1) & 0xFF;
        if (key == 'q' || key == 27)        // 'q' or ESC -- quit
            break;
        if (key == 'r')                     // 'r' -- send a report right now
            sendDayReport("ON-DEMAND REPORT");
    }
    // ===================== END OF PROCESSING LOOP ========================

    std::cout << "[main] shutting down...\n";

    // End-of-day report: print it and post it to Slack before we exit.
    sendDayReport("END OF DAY REPORT");
    if (slack.enabled()) {
        std::cout << "[slack] flushing pending messages...\n";
        slack.flush();
    }

    web.stop();
    cap.release();
    if (!headless)
        cv::destroyAllWindows();
    std::cout << "[main] done.\n";
    return 0;
}
