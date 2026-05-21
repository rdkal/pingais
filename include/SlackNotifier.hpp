#pragma once
//
// SlackNotifier.hpp
// -----------------------------------------------------------------------
// Posts messages to a Slack channel via an Incoming Webhook.
//
// All network I/O happens on a dedicated worker thread, so the 60 FPS
// OpenCV loop is never blocked waiting on an HTTP round-trip. Messages are
// queued with send() and delivered in order by the worker.
//
// If no webhook URL is supplied the notifier is simply disabled: enabled()
// returns false and send()/flush() become harmless no-ops. This keeps the
// program fully functional on a rig that has not been wired up to Slack.
//
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace pingais {

class SlackNotifier {
public:
    // `webhookUrl` is typically read from the SLACK_WEBHOOK_URL environment
    // variable. An empty string leaves the notifier disabled.
    explicit SlackNotifier(std::string webhookUrl);
    ~SlackNotifier();

    SlackNotifier(const SlackNotifier&)            = delete;
    SlackNotifier& operator=(const SlackNotifier&) = delete;

    bool enabled() const { return enabled_; }

    // Queue `text` for delivery to Slack. Returns immediately.
    void send(const std::string& text);

    // Block until every queued message has been delivered (or has failed).
    // Call this on shutdown so the end-of-day report is not dropped.
    void flush();

private:
    void worker();
    bool postToSlack(const std::string& text);

    std::string host_;        // scheme + host, e.g. "https://hooks.slack.com"
    std::string path_;        // webhook path, e.g. "/services/T00/B00/XXXX"
    bool        enabled_ = false;

    std::thread             thread_;
    std::mutex              mutex_;
    std::condition_variable cv_;       // wakes the worker when work arrives
    std::condition_variable cvDone_;   // wakes flush() when work completes
    std::deque<std::string> queue_;
    bool                    stop_       = false;
    bool                    processing_ = false;   // true while a POST is in flight
};

} // namespace pingais
