#pragma once
//
// WebServer.hpp
// -----------------------------------------------------------------------
// A tiny HTTP server (cpp-httplib) that runs on its OWN std::thread so it
// never blocks the high-speed OpenCV processing loop. It exposes:
//
//   GET /             -- the embedded HTML calibration + stats dashboard
//   GET /hsv          -- current HSV bounds as JSON (page reads this on load)
//   GET /update_hsv   -- live calibration; slider values are applied here
//   GET /stats        -- live statistics as JSON (page polls this every 500ms)
//
// All shared data is exchanged exclusively through SharedState, which is
// internally mutex-protected, so this class needs no locking of its own.
//
#include <memory>
#include <string>
#include <thread>

#include "SharedState.hpp"

// Forward declaration -- the full httplib.h is only pulled into the .cpp,
// keeping this header (and everything that includes it) light to compile.
namespace httplib { class Server; }

namespace pingais {

class WebServer {
public:
    WebServer(SharedState& state, int port);
    ~WebServer();

    // Non-copyable: it owns a server object and a running thread.
    WebServer(const WebServer&)            = delete;
    WebServer& operator=(const WebServer&) = delete;

    void start();   // spawn the listener thread
    void stop();    // stop the server and join the thread (also called by dtor)

private:
    void run();     // thread entry point -- blocks in listen()

    SharedState&                    state_;
    int                             port_;
    std::unique_ptr<httplib::Server> server_;
    std::thread                     thread_;
};

} // namespace pingais
