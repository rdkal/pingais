# Ping Pong Tracking System

Real-time table-tennis ball tracking for a **Raspberry Pi 4** with an
**overhead PS3 Eye camera**. It uses strictly traditional computer vision
(HSV colour masking + contour analysis — no deep learning, no YOLO) so it
stays fast on the Pi's ARM cores.

It tracks the ball, computes match statistics, serves a live web dashboard
for calibration, and posts an **end-of-day report to Slack**.

---

## Features

- **Ball tracking** — Gaussian blur, HSV threshold (`cv::inRange`), largest
  contour, sub-pixel centroid, trajectory trail.
- **Rally count** — counts how often the ball crosses the net line (the
  horizontal centre of the frame). Resets when the ball is lost for >2 s.
- **Ball speed** — Euclidean displacement over a 5-frame window, converted to
  **m/s and km/h** using the table-length calibration.
- **Bounce detection** — flags sharp "V-shape" reversals in the trajectory and
  logs each bounce coordinate (drawn on the frame as a heatmap of dots).
- **Time tracking** — active time (ball visible) vs dead time (ball missing).
- **Live web dashboard** (port `8080`) — six HSV sliders that update the mask
  instantly, plus a stats panel polled every 500 ms.
- **End-of-day Slack report** — a full session summary posted to a Slack
  channel on shutdown (or on demand).
- Two OpenCV windows: the raw feed (with overlays) and the HSV mask.

---

## Hardware

| Item     | Notes                                            |
|----------|--------------------------------------------------|
| Compute  | Raspberry Pi 4, 8 GB RAM (64-bit Raspberry Pi OS)|
| Camera   | PS3 Eye, mounted overhead, 60 FPS                |
| Ball     | Standard **orange** ping pong ball               |

The code also builds and runs on an x86-64 desktop for development.

---

## Dependencies

| Dependency  | Install                          | Used for                         |
|-------------|----------------------------------|-----------------------------------|
| Build tools | `build-essential` `cmake`        | compiling                         |
| OpenCV 4    | `libopencv-dev`                  | capture, vision, display          |
| OpenSSL     | `libssl-dev`                     | HTTPS posts to the Slack webhook  |
| cpp-httplib | *vendored* in `third_party/`     | web server + Slack client         |

`cpp-httplib` ships with the repo (`third_party/httplib.h`) — nothing extra
to install for it.

---

## Installation & Build

```bash
# 1. Install the system dependencies
sudo apt update
sudo apt install -y build-essential cmake libopencv-dev libssl-dev

# 2. Get the code
git clone <your-repo-url> pingais
cd pingais

# 3. Configure and build (Release = optimised; the ARM/Cortex-A72
#    tuning is applied automatically when building on the Pi)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

The binary is produced at `build/pingais`.

---

## Running

By default the program reads from a video file named `test_video.mp4` in the
current directory:

```bash
./build/pingais                 # uses ./test_video.mp4
./build/pingais my_clip.mp4     # or pass a path explicitly
```

Then open the dashboard in a browser: **http://localhost:8080/**

### Keyboard controls (focus an OpenCV window)

| Key       | Action                              |
|-----------|-------------------------------------|
| `q` / ESC | Quit (triggers the end-of-day report)|
| `r`       | Send the report to Slack right now  |

`Ctrl+C` in the terminal also shuts down cleanly and sends the report.

### Switching to a live webcam

Edit the configuration block near the top of `main.cpp`:

```cpp
constexpr bool USE_WEBCAM   = true;   // was false
constexpr int  WEBCAM_INDEX = 0;      // cv::VideoCapture(0)
```

Rebuild (`cmake --build build`). In webcam mode the program also requests
640x480 @ 60 FPS from the camera — the PS3 Eye's high-frame-rate mode.

---

## Calibration

### HSV colour bounds (live)

Open the dashboard and drag the six HSV sliders while watching the **HSV
Mask** window. Aim for a clean white blob where the ball is and black
everywhere else. Changes apply on the very next frame — no restart needed.

> Note: OpenCV's Hue channel is `0–179`. The sliders go to 255 (as
> specified); just keep the two Hue sliders within `0–179`.

### Speed calibration (edit and rebuild)

Speed is only accurate once the two placeholders in `main.cpp` match your
camera mount:

```cpp
constexpr double TABLE_PIXEL_LENGTH       = 600.0;  // table length in PIXELS
constexpr double REAL_TABLE_LENGTH_METERS = 2.74;   // regulation length (m)
```

Measure how many pixels the table's 2.74 m length spans in the overhead view
(e.g. read the endpoints off a still frame) and set `TABLE_PIXEL_LENGTH`.

---

## Slack end-of-day report

When the tracker shuts down it builds a session summary like this:

```
Ping Pong Tracker -- End of Day Report
Session started : 2026-05-21 14:10:30
Session duration: 1h 12m 30s
----------------------------------------
Rallies played    : 14
Net crossings     : 212
Longest rally     : 31 crossings
Total bounces     : 96
Top ball speed    : 9.42 m/s (33.91 km/h)
Average ball speed: 4.10 m/s
Ball in play      : 58m 12s
Idle / dead time  : 14m 18s
```

This report always prints to the terminal. To also post it to Slack:

1. In Slack, create an **Incoming Webhook**:
   `api.slack.com → Your Apps → Create New App → Incoming Webhooks →
   Activate → Add New Webhook to Workspace`, pick a channel, and copy the
   webhook URL (`https://hooks.slack.com/services/...`).
2. Export it before launching the tracker:

   ```bash
   export SLACK_WEBHOOK_URL="https://hooks.slack.com/services/XXX/YYY/ZZZ"
   ./build/pingais
   ```

If `SLACK_WEBHOOK_URL` is not set, Slack is simply disabled and the report
prints to the terminal only. Posting happens on a background thread, so it
never slows the video processing loop.

---

## HTTP API

The embedded web server exposes:

| Endpoint       | Method | Purpose                                        |
|----------------|--------|------------------------------------------------|
| `/`            | GET    | The HTML calibration + stats dashboard          |
| `/hsv`         | GET    | Current HSV bounds as JSON                      |
| `/update_hsv`  | GET    | Apply slider values, e.g. `?lowH=5&highH=24...` |
| `/stats`       | GET    | Live statistics as JSON                         |

---

## Project structure

```
pingais/
├── CMakeLists.txt          Build script (OpenCV + OpenSSL + pthread, ARM tuning)
├── main.cpp                Capture loop, HUD overlays, report wiring
├── include/
│   ├── SharedState.hpp     Mutex-guarded data shared across threads
│   ├── BallTracker.hpp     Colour/contour ball detection
│   ├── StatsEngine.hpp     Rally / speed / bounce / time + session totals
│   ├── WebServer.hpp       cpp-httplib dashboard server
│   └── SlackNotifier.hpp   Slack webhook client (worker thread)
├── src/                    Implementations of the modules above
└── third_party/
    └── httplib.h           Vendored cpp-httplib single header
```

The processing pipeline runs on the main thread; the web server and the
Slack notifier each run on their own `std::thread`. All cross-thread data
goes through `SharedState`, which is internally `std::mutex`-protected.
