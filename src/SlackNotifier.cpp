//
// SlackNotifier.cpp -- Slack Incoming Webhook delivery on a worker thread.
//
#include "SlackNotifier.hpp"

#include <cstdio>
#include <iostream>

#include "httplib.h"   // HTTPS support is enabled project-wide via CMake
                       // (-DCPPHTTPLIB_OPENSSL_SUPPORT) so https:// works.

namespace pingais {
namespace {

// Escape a string so it can be embedded safely inside a JSON string value.
std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (const char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x",
                                  static_cast<unsigned int>(
                                      static_cast<unsigned char>(c)));
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

} // namespace

SlackNotifier::SlackNotifier(std::string webhookUrl) {
    if (webhookUrl.empty())
        return;   // stays disabled -- send()/flush() become no-ops

    // Split "https://host[:port]/path..." into a host part and a path part,
    // which is the shape httplib::Client expects.
    const std::size_t schemeEnd = webhookUrl.find("://");
    if (schemeEnd == std::string::npos) {
        std::cerr << "[slack] ignoring malformed SLACK_WEBHOOK_URL "
                     "(missing scheme)\n";
        return;
    }
    const std::size_t pathStart = webhookUrl.find('/', schemeEnd + 3);
    if (pathStart == std::string::npos) {
        host_ = webhookUrl;
        path_ = "/";
    } else {
        host_ = webhookUrl.substr(0, pathStart);
        path_ = webhookUrl.substr(pathStart);
    }

    enabled_ = true;
    thread_  = std::thread(&SlackNotifier::worker, this);
}

SlackNotifier::~SlackNotifier() {
    if (!enabled_)
        return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable())
        thread_.join();
}

void SlackNotifier::send(const std::string& text) {
    if (!enabled_)
        return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.push_back(text);
    }
    cv_.notify_one();
}

void SlackNotifier::flush() {
    if (!enabled_)
        return;
    std::unique_lock<std::mutex> lock(mutex_);
    cvDone_.wait(lock, [this] { return queue_.empty() && !processing_; });
}

void SlackNotifier::worker() {
    while (true) {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });

        // Drain whatever is queued even after stop_ is set, so a report sent
        // moments before shutdown still goes out.
        if (queue_.empty()) {
            if (stop_)
                return;
            continue;
        }

        std::string message = std::move(queue_.front());
        queue_.pop_front();
        processing_ = true;
        lock.unlock();

        postToSlack(message);   // blocking HTTP -- but on this thread only

        lock.lock();
        processing_ = false;
        cvDone_.notify_all();
    }
}

bool SlackNotifier::postToSlack(const std::string& text) {
    httplib::Client client(host_);
    // Bounded timeouts so a network hiccup cannot stall shutdown indefinitely.
    client.set_connection_timeout(5, 0);
    client.set_read_timeout(5, 0);
    client.set_write_timeout(5, 0);

    const std::string body = "{\"text\":\"" + jsonEscape(text) + "\"}";
    const auto res = client.Post(path_, body, "application/json");

    if (!res) {
        std::cerr << "[slack] delivery failed: "
                  << httplib::to_string(res.error()) << '\n';
        return false;
    }
    if (res->status != 200) {
        std::cerr << "[slack] delivery rejected: HTTP " << res->status
                  << " -- " << res->body << '\n';
        return false;
    }
    std::cout << "[slack] report delivered\n";
    return true;
}

} // namespace pingais
