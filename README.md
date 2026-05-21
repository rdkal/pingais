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

```bash
./build/pingais                 # default source (./test_video.mp4)
./build/pingais my_clip.mp4     # an explicit video file
./build/pingais webcam          # live camera 0 (the overhead PS3 Eye)
```

Then open the dashboard in a browser: **http://localhost:8080/**

### Runtime options (environment variables)

One binary can be reconfigured without recompiling — the systemd deployment
below relies on these:

| Variable            | Values                        | Purpose                                      |
|---------------------|-------------------------------|----------------------------------------------|
| `PINGAIS_SOURCE`    | `webcam`, a number, or a path | Capture source (overridden by `argv[1]`)     |
| `PINGAIS_HEADLESS`  | `1` / `0`                     | `1` = no OpenCV windows (web dashboard only) |
| `SLACK_WEBHOOK_URL` | a Slack Incoming Webhook URL  | Enables the end-of-day Slack report          |

Example — live camera, headless, with Slack:

```bash
export SLACK_WEBHOOK_URL="https://hooks.slack.com/services/XXX/YYY/ZZZ"
PINGAIS_SOURCE=webcam PINGAIS_HEADLESS=1 ./build/pingais
```

In webcam mode the program requests 640x480 @ 60 FPS — the PS3 Eye's
high-frame-rate mode.

### Keyboard controls (windowed mode — focus an OpenCV window)

| Key       | Action                                |
|-----------|---------------------------------------|
| `q` / ESC | Quit (triggers the end-of-day report) |
| `r`       | Send the report to Slack right now    |

`Ctrl+C` (SIGINT) and `systemctl stop` (SIGTERM) also shut down cleanly and
send the end-of-day report.

### Compile-time defaults

`USE_WEBCAM`, `VIDEO_PATH`, `WEB_PORT` and the speed-calibration placeholders
live in the configuration block at the top of `main.cpp`. The environment
variables above override the source/display defaults at runtime.

---

## Deploy to a Raspberry Pi (systemd service)

For an always-on rig you want the tracker to start on boot, restart itself if
it crashes, and keep running after you close the SSH session. The `deploy/`
directory handles all of that:

```
deploy/
├── install.sh        One-shot installer (build + install + enable service)
├── pingais.service   systemd unit template
└── pingais.env       Service configuration (Slack URL, source, headless)
```

### 1. Copy the project onto the Pi

```bash
git clone <your-repo-url> pingais
cd pingais
```

### 2. Run the installer

```bash
sudo ./deploy/install.sh
```

It will:

- install the build dependencies (`build-essential cmake libopencv-dev libssl-dev`);
- compile an optimised, **Cortex-A72-tuned** binary and install it to
  `/usr/local/bin/pingais`;
- create the data directory `/opt/pingais` (the service's working directory);
- install the config file to `/etc/pingais/pingais.env`;
- install and **enable** the `pingais` systemd service (so it starts on boot);
- add your user to the `video` group so the service can open the camera.

### 3. Configure

Edit `/etc/pingais/pingais.env`:

```ini
SLACK_WEBHOOK_URL=https://hooks.slack.com/services/XXX/YYY/ZZZ
PINGAIS_SOURCE=webcam
PINGAIS_HEADLESS=1
```

If you use a video file instead of a camera, copy it into `/opt/pingais/`
and set `PINGAIS_SOURCE` to its filename.

### 4. Start it

```bash
sudo systemctl start pingais       # start now
journalctl -u pingais -f           # follow the live logs / [STATS] lines
```

The dashboard is then reachable from any device on the network at
**http://&lt;pi-ip&gt;:8080/**.

### Managing the service

| Command                          | What it does                              |
|-----------------------------------|-------------------------------------------|
| `sudo systemctl status pingais`   | Show current state                        |
| `sudo systemctl restart pingais`  | Apply config changes from `pingais.env`   |
| `sudo systemctl stop pingais`     | Stop (sends the end-of-day Slack report)  |
| `sudo systemctl disable pingais`  | Stop starting it on boot                  |
| `journalctl -u pingais -f`        | Follow the logs                           |

Stopping the service sends `SIGTERM`, which the program handles gracefully —
so **the end-of-day report is posted to Slack every time the service is
stopped** (including on a clean Pi shutdown).

### Headless vs windowed on the Pi

The service runs **headless** by default (`PINGAIS_HEADLESS=1`): no OpenCV
windows, just the web dashboard — ideal for a Pi with no monitor. To show the
two OpenCV windows on an attached monitor instead, set `PINGAIS_HEADLESS=0`
in `pingais.env`, then uncomment the `DISPLAY` / `XAUTHORITY` lines in
`/etc/systemd/system/pingais.service` (the Pi must be set to boot into the
desktop with autologin) and run
`sudo systemctl daemon-reload && sudo systemctl restart pingais`.

### Updating after a code change

```bash
cd pingais && git pull
sudo ./deploy/install.sh           # rebuilds and reinstalls
sudo systemctl restart pingais
```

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
├── deploy/
│   ├── install.sh          Raspberry Pi installer (build + systemd service)
│   ├── pingais.service     systemd unit template
│   └── pingais.env         Service configuration template
└── third_party/
    └── httplib.h           Vendored cpp-httplib single header
```

The processing pipeline runs on the main thread; the web server and the
Slack notifier each run on their own `std::thread`. All cross-thread data
goes through `SharedState`, which is internally `std::mutex`-protected.
