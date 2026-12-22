#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include "engine.h"

// Tiny HTTP server for the dashboard. Binds to 127.0.0.1 only; every API call needs the random
// per-run token, the Host header must be the loopback address (blocks DNS rebinding) and
// cross-origin POSTs are refused.
class HttpServer {
public:
    bool Start(Engine* e, const std::wstring& uiDir, int preferredPort);
    void Stop();
    int Port() const { return port_; }
    std::string Url() const { return "http://127.0.0.1:" + std::to_string(port_) + "/?t=" + token_; }

    std::function<std::string()> appJson;                                   // extra app info (theme, autostart...)
    std::function<bool(const std::map<std::string, std::string>&)> onCommand; // app-level commands; return true if handled

private:
    void AcceptMain();
    void PushMain();
    void Handle(SOCKET s);
    std::string Command(const std::map<std::string, std::string>& q);

    Engine* eng_ = nullptr;
    std::wstring ui_;
    SOCKET ls_ = INVALID_SOCKET;
    int port_ = 0;
    std::string token_;
    std::atomic<bool> stop_{false};
    std::atomic<int> active_{0};
    std::thread accept_, push_;
    std::mutex sm_;
    std::vector<SOCKET> sse_;
};
