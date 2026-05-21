//
// WebServer.cpp -- cpp-httplib server, embedded dashboard, JSON endpoints.
//
#include "WebServer.hpp"

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <sstream>

#include "httplib.h"   // single-header library, vendored under third_party/

namespace pingais {
namespace {

// ---------------------------------------------------------------------------
// The entire dashboard is embedded as one raw string literal so the binary
// is fully self-contained -- nothing else needs to be deployed to the Pi.
//
//   * Six 0-255 range sliders for the HSV bounds; moving any of them issues
//     a (debounced) GET /update_hsv so cv::inRange updates instantly.
//   * A live stats panel that polls GET /stats every 500 ms.
// ---------------------------------------------------------------------------
const char* const kDashboardHtml = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Ping Pong Tracker - Live Dashboard</title>
<style>
  :root { color-scheme: dark; }
  * { box-sizing: border-box; }
  body { font-family: system-ui, -apple-system, sans-serif; background:#10141b;
         color:#e7ebf0; margin:0; padding:26px; }
  h1 { font-size:21px; margin:0 0 2px; }
  .sub { color:#74808f; font-size:13px; margin-bottom:22px; }
  .grid { display:flex; flex-wrap:wrap; gap:20px; }
  .card { background:#1a212c; border:1px solid #29323f; border-radius:12px;
          padding:20px 22px; flex:1 1 340px; }
  .card h2 { font-size:15px; margin:0 0 16px; color:#9ecbff;
             text-transform:uppercase; letter-spacing:.06em; }
  .slider-row { margin-bottom:15px; }
  .slider-row label { display:flex; justify-content:space-between;
                      font-size:13px; margin-bottom:5px; color:#c4ccd6; }
  .slider-row label span { color:#ff9a3c; font-weight:700;
                           font-variant-numeric:tabular-nums; }
  input[type=range] { width:100%; accent-color:#ff7a1a; }
  .swatch { height:38px; border-radius:8px; margin-top:10px;
            border:1px solid #29323f; }
  .stat { display:flex; justify-content:space-between; align-items:center;
          padding:9px 0; border-bottom:1px solid #232c38; font-size:14px; }
  .stat:last-child { border-bottom:none; }
  .stat .k { color:#9aa6b4; }
  .stat .v { font-weight:700; font-variant-numeric:tabular-nums; }
  .pill { display:inline-block; padding:3px 11px; border-radius:99px;
          font-size:12px; font-weight:700; }
  .on  { background:#1f7a3f; color:#d6ffe4; }
  .off { background:#7a2b2b; color:#ffd9d9; }
</style>
</head>
<body>
  <h1>Ping Pong Tracker</h1>
  <div class="sub">Raspberry Pi 4 &middot; overhead PS3 Eye &middot; traditional OpenCV tracking</div>
  <div class="grid">
    <div class="card">
      <h2>HSV Calibration</h2>
      <div id="sliders"></div>
      <div class="swatch" id="swatch"></div>
    </div>
    <div class="card">
      <h2>Live Stats</h2>
      <div class="stat"><span class="k">Ball</span><span class="v" id="s_ball">&ndash;</span></div>
      <div class="stat"><span class="k">Rally count</span><span class="v" id="s_rally">0</span></div>
      <div class="stat"><span class="k">Speed</span><span class="v" id="s_speed">0.00 m/s</span></div>
      <div class="stat"><span class="k">Speed (km/h)</span><span class="v" id="s_kmh">0.0</span></div>
      <div class="stat"><span class="k">Bounces</span><span class="v" id="s_bounce">0</span></div>
      <div class="stat"><span class="k">Last bounce</span><span class="v" id="s_lastb">&ndash;</span></div>
      <div class="stat"><span class="k">Active time</span><span class="v" id="s_active">0.0 s</span></div>
      <div class="stat"><span class="k">Dead time</span><span class="v" id="s_dead">0.0 s</span></div>
      <div class="stat"><span class="k">Processing FPS</span><span class="v" id="s_fps">0.0</span></div>
    </div>
  </div>
<script>
// Six HSV fields, rendered as 0-255 range sliders.
const FIELDS = [
  ["lowH","Low Hue"],  ["lowS","Low Saturation"],  ["lowV","Low Value"],
  ["highH","High Hue"],["highS","High Saturation"],["highV","High Value"]
];
const state = {};
const box = document.getElementById("sliders");

FIELDS.forEach(([key, label]) => {
  const row = document.createElement("div");
  row.className = "slider-row";
  row.innerHTML =
    '<label>' + label + '<span id="lbl_' + key + '">0</span></label>' +
    '<input type="range" min="0" max="255" id="in_' + key + '">';
  box.appendChild(row);
  row.querySelector("input").addEventListener("input", (e) => {
    state[key] = +e.target.value;
    document.getElementById("lbl_" + key).textContent = e.target.value;
    pushHsv();
  });
});

// Debounce so dragging a slider does not flood the Pi with requests.
let pushTimer = null;
function pushHsv() {
  clearTimeout(pushTimer);
  pushTimer = setTimeout(() => {
    const query = FIELDS.map(([k]) => k + "=" + state[k]).join("&");
    fetch("/update_hsv?" + query).catch(() => {});
    updateSwatch();
  }, 60);
}

// Approximate preview of the colour band the mask is currently tuned to.
function updateSwatch() {
  const hueDeg = ((state.lowH + state.highH) / 2) * 2; // OpenCV hue 0-179 -> deg
  document.getElementById("swatch").style.background =
    "hsl(" + hueDeg + ", 100%, 50%)";
}

function applyHsv(d) {
  FIELDS.forEach(([k]) => {
    state[k] = d[k];
    document.getElementById("in_" + k).value = d[k];
    document.getElementById("lbl_" + k).textContent = d[k];
  });
  updateSwatch();
}

// Load the current bounds once so the sliders start in the right place.
fetch("/hsv").then((r) => r.json()).then(applyHsv).catch(() => {});

// Poll the live statistics every 500 ms.
function poll() {
  fetch("/stats").then((r) => r.json()).then((s) => {
    const ball = document.getElementById("s_ball");
    if (s.ballDetected) {
      ball.innerHTML = '<span class="pill on">tracking (' +
        s.ballX.toFixed(0) + ", " + s.ballY.toFixed(0) + ')</span>';
    } else {
      ball.innerHTML = '<span class="pill off">lost</span>';
    }
    document.getElementById("s_rally").textContent  = s.rallyCount;
    document.getElementById("s_speed").textContent  = s.speedMps.toFixed(2) + " m/s";
    document.getElementById("s_kmh").textContent    = s.speedKmh.toFixed(1);
    document.getElementById("s_bounce").textContent = s.bounceCount;
    document.getElementById("s_lastb").textContent  =
      s.bounceCount > 0
        ? "(" + s.lastBounceX.toFixed(0) + ", " + s.lastBounceY.toFixed(0) + ")"
        : "–";
    document.getElementById("s_active").textContent = s.activeTimeSec.toFixed(1) + " s";
    document.getElementById("s_dead").textContent   = s.deadTimeSec.toFixed(1) + " s";
    document.getElementById("s_fps").textContent    = s.processingFps.toFixed(1);
  }).catch(() => {});
}
setInterval(poll, 500);
poll();
</script>
</body>
</html>)HTML";

// Serialise the HSV bounds to JSON -- consumed by the page on load.
std::string hsvToJson(const HSVConfig& c) {
    std::ostringstream os;
    os << '{'
       << "\"lowH\":"  << c.lowH  << ',' << "\"lowS\":"  << c.lowS  << ','
       << "\"lowV\":"  << c.lowV  << ',' << "\"highH\":" << c.highH << ','
       << "\"highS\":" << c.highS << ',' << "\"highV\":" << c.highV
       << '}';
    return os.str();
}

// Serialise the live statistics to JSON -- polled by the page every 500 ms.
std::string statsToJson(const LiveStats& s) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(2);
    os << '{'
       << "\"ballDetected\":"  << (s.ballDetected ? "true" : "false") << ','
       << "\"ballX\":"         << s.ballX         << ','
       << "\"ballY\":"         << s.ballY         << ','
       << "\"rallyCount\":"    << s.rallyCount    << ','
       << "\"speedMps\":"      << s.speedMps      << ','
       << "\"speedKmh\":"      << s.speedKmh      << ','
       << "\"bounceCount\":"   << s.bounceCount   << ','
       << "\"lastBounceX\":"   << s.lastBounceX   << ','
       << "\"lastBounceY\":"   << s.lastBounceY   << ','
       << "\"activeTimeSec\":" << s.activeTimeSec << ','
       << "\"deadTimeSec\":"   << s.deadTimeSec   << ','
       << "\"processingFps\":" << s.processingFps
       << '}';
    return os.str();
}

} // namespace

WebServer::WebServer(SharedState& state, int port)
    : state_(state),
      port_(port),
      server_(std::make_unique<httplib::Server>()) {

    // --- GET /  -- the embedded dashboard ---------------------------------
    server_->Get("/", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(kDashboardHtml, "text/html");
    });

    // --- GET /hsv  -- current bounds, so the sliders start correct --------
    server_->Get("/hsv", [this](const httplib::Request&, httplib::Response& res) {
        res.set_content(hsvToJson(state_.hsv()), "application/json");
    });

    // --- GET /update_hsv  -- LIVE CALIBRATION -----------------------------
    // Each slider sends its value here; we clamp it, write it back through
    // the mutex-protected SharedState, and the OpenCV loop picks it up on
    // its very next frame.
    server_->Get("/update_hsv", [this](const httplib::Request& req,
                                       httplib::Response& res) {
        HSVConfig cfg = state_.hsv();
        auto apply = [&](const char* key, int& field) {
            if (req.has_param(key)) {
                try {
                    field = std::clamp(std::stoi(req.get_param_value(key)), 0, 255);
                } catch (const std::exception&) {
                    // Ignore a malformed value -- keep the previous one.
                }
            }
        };
        apply("lowH",  cfg.lowH);  apply("lowS",  cfg.lowS);  apply("lowV",  cfg.lowV);
        apply("highH", cfg.highH); apply("highS", cfg.highS); apply("highV", cfg.highV);
        state_.setHsv(cfg);
        res.set_content(hsvToJson(cfg), "application/json");
    });

    // --- GET /stats  -- live statistics payload ---------------------------
    server_->Get("/stats", [this](const httplib::Request&, httplib::Response& res) {
        res.set_content(statsToJson(state_.stats()), "application/json");
    });
}

WebServer::~WebServer() {
    stop();
}

void WebServer::start() {
    thread_ = std::thread(&WebServer::run, this);
    // Give the listener a moment to bind so the URL we print is already live.
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    std::cout << "[web] dashboard ready at http://localhost:" << port_ << "/\n";
}

void WebServer::run() {
    // listen() blocks this thread until stop() is called from another thread.
    if (!server_->listen("0.0.0.0", port_)) {
        std::cerr << "[web] ERROR: could not bind to port " << port_
                  << " (is it already in use?)\n";
    }
}

void WebServer::stop() {
    if (server_)
        server_->stop();
    if (thread_.joinable())
        thread_.join();
}

} // namespace pingais
