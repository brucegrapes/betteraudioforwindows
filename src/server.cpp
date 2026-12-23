#include "server.h"
#include <bcrypt.h>
#include <shellapi.h>

static std::string UrlDecode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '+') o += ' ';
        else if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) { o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else o += s[i];
    }
    return o;
}

static std::map<std::string, std::string> ParseForm(const std::string& s) {
    std::map<std::string, std::string> m;
    size_t p = 0;
    while (p <= s.size()) {
        size_t e = s.find('&', p); if (e == std::string::npos) e = s.size();
        std::string kv = s.substr(p, e - p);
        size_t eq = kv.find('=');
        if (!kv.empty()) m[UrlDecode(kv.substr(0, eq))] = eq == std::string::npos ? "" : UrlDecode(kv.substr(eq + 1));
        p = e + 1;
    }
    return m;
}

static bool SendAll(SOCKET s, const std::string& d) {
    size_t off = 0;
    while (off < d.size()) { int n = send(s, d.data() + off, (int)std::min<size_t>(d.size() - off, 1 << 20), 0); if (n <= 0) return false; off += n; }
    return true;
}

static void Reply(SOCKET s, int code, const char* status, const char* type, const std::string& body) {
    std::string h = "HTTP/1.1 " + std::to_string(code) + " " + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string(body.size()) +
                    "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\nX-Frame-Options: DENY\r\nConnection: close\r\n\r\n";
    SendAll(s, h + body);
}

bool HttpServer::Start(Engine* e, const std::wstring& uiDir, int preferredPort) {
    eng_ = e; ui_ = uiDir;
    WSADATA wd; if (WSAStartup(MAKEWORD(2, 2), &wd)) return false;
    unsigned char rnd[16];
    if (BCryptGenRandom(nullptr, rnd, sizeof rnd, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return false;
    char hex[40]; for (int i = 0; i < 16; i++) snprintf(hex + 2 * i, 3, "%02x", rnd[i]);
    token_ = hex;
    for (int attempt = 0; attempt < 21; attempt++) {
        int port = attempt < 20 ? preferredPort + attempt : 0;
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return false;
        BOOL excl = TRUE; setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&excl, sizeof excl);
        sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons((u_short)port); inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
        if (bind(s, (sockaddr*)&a, sizeof a) == 0 && listen(s, 16) == 0) {
            int len = sizeof a; getsockname(s, (sockaddr*)&a, &len);
            ls_ = s; port_ = ntohs(a.sin_port); break;
        }
        closesocket(s);
    }
    if (ls_ == INVALID_SOCKET) return false;
    accept_ = std::thread([this] { AcceptMain(); });
    push_ = std::thread([this] { PushMain(); });
    Log("server: listening on 127.0.0.1:%d", port_);
    return true;
}

void HttpServer::Stop() {
    if (!accept_.joinable()) return;
    stop_ = true;
    closesocket(ls_);
    accept_.join(); push_.join();
    { std::lock_guard<std::mutex> lk(sm_); for (auto s : sse_) closesocket(s); sse_.clear(); }
    for (int i = 0; i < 50 && active_ > 0; i++) Sleep(20);
    WSACleanup();
}

void HttpServer::AcceptMain() {
    while (!stop_) {
        fd_set fs; FD_ZERO(&fs); FD_SET(ls_, &fs);
        timeval tv = {0, 200000};
        if (select(0, &fs, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET c = accept(ls_, nullptr, nullptr);
        if (c == INVALID_SOCKET) continue;
        DWORD to = 3000; setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof to); setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, (const char*)&to, sizeof to);
        active_++;
        std::thread([this, c] { Handle(c); active_--; }).detach();
    }
}

void HttpServer::PushMain() {
    int lastVer = -1; ULONGLONG lastState = 0;
    while (!stop_) {
        Sleep(50);
        std::vector<SOCKET> socks; { std::lock_guard<std::mutex> lk(sm_); socks = sse_; }
        eng_->SetViewers((int)socks.size());
        if (socks.empty()) { lastVer = -1; continue; }
        std::string msg = "event: m\ndata: " + eng_->MetersJson() + "\n\n";
        ULONGLONG now = GetTickCount64();
        int ver = eng_->stateVersion.load();
        if (ver != lastVer || now - lastState > 1000) {
            msg += "event: s\ndata: {\"state\":" + eng_->StateJson() + ",\"app\":" + (appJson ? appJson() : std::string("{}")) + "}\n\n";
            lastVer = ver; lastState = now;
        }
        std::vector<SOCKET> dead;
        for (auto s : socks) if (!SendAll(s, msg)) dead.push_back(s);
        if (!dead.empty()) {
            std::lock_guard<std::mutex> lk(sm_);
            for (auto s : dead) { closesocket(s); sse_.erase(std::remove(sse_.begin(), sse_.end(), s), sse_.end()); }
        }
    }
}

std::string HttpServer::Command(const std::map<std::string, std::string>& q) {
    auto get = [&](const char* k) { auto it = q.find(k); return it == q.end() ? std::string() : it->second; };
    std::string op = get("op");
    if (onCommand && onCommand(q)) return "";
    if (op == "mode") eng_->SetMode(atoi(get("v").c_str()));
    else if (op == "preset") { if (!eng_->ApplyPreset(get("id"))) return "unknown preset"; }
    else if (op == "savePreset") { if (!eng_->SavePreset(get("name"))) return "That name is empty, too long or used by a built-in preset (at most 24 own presets)"; }
    else if (op == "deletePreset") { if (!eng_->DeletePreset(get("id"))) return "unknown preset"; }
    else if (op == "param") eng_->SetParam(atoi(get("id").c_str()), (float)atof(get("v").c_str()));
    else if (op == "rule") { if (!eng_->SetRule(Lower(get("key")), atoi(get("v").c_str()))) return "bad rule"; }
    else if (op == "bypass") eng_->SetBypass(get("v") == "1");
    else if (op == "test") eng_->SpeakerTest(atoi(get("ch").c_str()));
    else if (op == "demoStart") return eng_->DemoStart(get("free") == "1");
    else if (op == "demoStop") eng_->DemoStop();
    else if (op == "demoMove") eng_->DemoMove((float)atof(get("x").c_str()), (float)atof(get("y").c_str()), atoi(get("sel").c_str()));
    else if (op == "volume") eng_->SetVolume((float)atof(get("v").c_str()));
    else if (op == "mute") eng_->SetMute(get("v") == "1");
    else if (op == "target") eng_->SetTarget(U2W(get("id")));
    else if (op == "sink") eng_->SetSink(U2W(get("id")));
    else if (op == "room") { dsp::RoomLayout r; if (!r.FromCsv(get("v"))) return "bad room layout"; eng_->SetRoom(r); }
    else if (op == "roomReset") eng_->ResetRoom();
    else if (op == "volumeMixer") ShellExecuteW(nullptr, L"open", L"ms-settings:apps-volume", nullptr, nullptr, SW_SHOWNORMAL);
    else if (op == "soundSettings") ShellExecuteW(nullptr, L"open", L"ms-settings:sound", nullptr, nullptr, SW_SHOWNORMAL);
    else return "unknown command";
    return "";
}

void HttpServer::Handle(SOCKET s) {
    std::string req; char buf[4096];
    size_t hdrEnd = std::string::npos;
    while (req.size() < 32768) {
        int n = recv(s, buf, sizeof buf, 0); if (n <= 0) break;
        req.append(buf, n);
        if ((hdrEnd = req.find("\r\n\r\n")) != std::string::npos) break;
    }
    if (hdrEnd == std::string::npos) { closesocket(s); return; }
    std::string head = req.substr(0, hdrEnd), body = req.substr(hdrEnd + 4);
    size_t le = head.find("\r\n");
    std::string line = head.substr(0, le);
    std::map<std::string, std::string> hdr;
    size_t p = le == std::string::npos ? head.size() : le + 2;
    while (p < head.size()) {
        size_t e = head.find("\r\n", p); if (e == std::string::npos) e = head.size();
        std::string h = head.substr(p, e - p); size_t c = h.find(':');
        if (c != std::string::npos) { std::string v = h.substr(c + 1); v.erase(0, v.find_first_not_of(' ')); hdr[Lower(h.substr(0, c))] = v; }
        p = e + 2;
    }
    size_t sp1 = line.find(' '), sp2 = line.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos) { closesocket(s); return; }
    std::string method = line.substr(0, sp1), target = line.substr(sp1 + 1, sp2 - sp1 - 1);
    std::string path = target, query;
    size_t qm = target.find('?'); if (qm != std::string::npos) { path = target.substr(0, qm); query = target.substr(qm + 1); }
    auto q = ParseForm(query);

    // Host header must be our loopback address (defeats DNS-rebinding attacks).
    std::string host = Lower(hdr["host"]), p1 = "127.0.0.1:" + std::to_string(port_), p2 = "localhost:" + std::to_string(port_);
    if (host != p1 && host != p2) { Reply(s, 403, "Forbidden", "text/plain", "bad host"); closesocket(s); return; }
    auto origin = hdr.find("origin");
    if (origin != hdr.end() && Lower(origin->second) != "http://" + p1 && Lower(origin->second) != "http://" + p2) {
        Reply(s, 403, "Forbidden", "text/plain", "bad origin"); closesocket(s); return;
    }

    static const struct { const char* path; const wchar_t* file; const char* type; } kStatic[] = {
        {"/", L"index.html", "text/html; charset=utf-8"}, {"/index.html", L"index.html", "text/html; charset=utf-8"},
        {"/app.css", L"app.css", "text/css; charset=utf-8"}, {"/app.js", L"app.js", "text/javascript; charset=utf-8"},
        {"/demo.css", L"demo.css", "text/css; charset=utf-8"}, {"/demo.js", L"demo.js", "text/javascript; charset=utf-8"},
        {"/logo-mark.png", L"logo-mark.png", "image/png"}};
    if (method == "GET") {
        for (auto& st : kStatic) if (path == st.path) {
            std::wstring fn = ui_ + L"\\" + st.file;
            FILE* f = _wfopen(fn.c_str(), L"rb"); std::string data;
            if (f) { char b[8192]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) data.append(b, n); fclose(f); Reply(s, 200, "OK", st.type, data); }
            else Reply(s, 404, "Not Found", "text/plain", "missing ui file");
            closesocket(s); return;
        }
    }
    if (q["t"] != token_) { Reply(s, 403, "Forbidden", "text/plain", "bad token"); closesocket(s); return; }

    if (method == "GET" && path == "/events") {
        std::string h = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\nConnection: keep-alive\r\nX-Accel-Buffering: no\r\n\r\nretry: 1000\n\n";
        if (SendAll(s, h)) { DWORD to = 1000; setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&to, sizeof to); std::lock_guard<std::mutex> lk(sm_); sse_.push_back(s); }
        else closesocket(s);
        return;
    }
    if (method == "GET" && path == "/api/meta") {
        Reply(s, 200, "OK", "application/json", "{\"meta\":" + eng_->MetaJson() + ",\"app\":" + (appJson ? appJson() : std::string("{}")) + "}");
        closesocket(s); return;
    }
    if (method == "GET" && path == "/api/state") {
        Reply(s, 200, "OK", "application/json", "{\"state\":" + eng_->StateJson() + ",\"app\":" + (appJson ? appJson() : std::string("{}")) + "}");
        closesocket(s); return;
    }
    if (method == "GET" && path == "/api/demo") { Reply(s, 200, "OK", "application/json", eng_->DemoJson()); closesocket(s); return; }
    if (method == "POST" && path == "/api/cmd") {
        size_t clen = (size_t)atoi(hdr["content-length"].c_str());
        if (clen > 65536) { Reply(s, 413, "Too Large", "text/plain", ""); closesocket(s); return; }
        while (body.size() < clen) { int n = recv(s, buf, sizeof buf, 0); if (n <= 0) break; body.append(buf, n); }
        std::string err = Command(ParseForm(body.substr(0, clen)));
        if (!err.empty()) Reply(s, 400, "Bad Request", "application/json", "{\"error\":" + JStr(err) + "}");
        else Reply(s, 200, "OK", "application/json", "{\"ok\":true}");
        closesocket(s); return;
    }
    Reply(s, 404, "Not Found", "text/plain", "not found");
    closesocket(s);
}
