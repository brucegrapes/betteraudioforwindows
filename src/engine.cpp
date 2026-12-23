// BetterAudioForWindows audio engine.
//  * Per-app capture uses the documented Windows "process loopback" API (Windows 10 build 20348+):
//    it only reads an app's audio, it never changes the app, the device or the driver.
//  * The upmixed channels are played as an ordinary shared-mode stream on the 5.1 output.
//  * The dashboard meters read a standard loopback of that output.
// Nothing here installs drivers, touches the device's effect (APO) chain, or edits device settings.
#include "engine.h"
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <audioclientactivationparams.h>
#include <functiondiscoverykeys_devpkey.h>
#include <avrt.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <xmmintrin.h>
#include <pmmintrin.h>
#include <unordered_map>
#include <set>

using Microsoft::WRL::ComPtr;
using namespace dsp;

static const int kRate = 48000;
static const int kBands = 40;
static const int kMaxBlock = 9600;
static const PROPERTYKEY kDevFormatKey = {{0xf19f064d, 0x082c, 0x4e27, {0xbc, 0x73, 0x68, 0x82, 0xa1, 0xbb, 0x8e, 0x4c}}, 0};

// ------------------------------------------------------------------------------------------------
// Single-producer / single-consumer ring of 5.1 frames
// ------------------------------------------------------------------------------------------------
class Ring {
public:
    static constexpr size_t kC = 6;
    void init(size_t frames) { cap_ = frames; buf_.assign(frames * kC, 0.f); r_ = 0; w_ = 0; }
    size_t avail() const { return (size_t)(w_.load(std::memory_order_acquire) - r_.load(std::memory_order_relaxed)); }
    size_t write(const float* s, size_t n) {
        uint64_t w = w_.load(std::memory_order_relaxed), r = r_.load(std::memory_order_acquire);
        size_t freeF = cap_ - (size_t)(w - r);
        if (n > freeF) n = freeF;
        size_t k = (size_t)(w % cap_), a = std::min(n, cap_ - k);
        memcpy(&buf_[k * kC], s, a * kC * sizeof(float));
        if (n > a) memcpy(buf_.data(), s + a * kC, (n - a) * kC * sizeof(float));
        w_.store(w + n, std::memory_order_release);
        return n;
    }
    size_t read(float* d, size_t n) {
        uint64_t r = r_.load(std::memory_order_relaxed), w = w_.load(std::memory_order_acquire);
        size_t av = (size_t)(w - r); if (n > av) n = av;
        size_t k = (size_t)(r % cap_), a = std::min(n, cap_ - k);
        memcpy(d, &buf_[k * kC], a * kC * sizeof(float));
        if (n > a) memcpy(d + a * kC, buf_.data(), (n - a) * kC * sizeof(float));
        r_.store(r + n, std::memory_order_release);
        return n;
    }
    void skip(size_t n) { uint64_t r = r_.load(std::memory_order_relaxed); size_t av = avail(); if (n > av) n = av; r_.store(r + n, std::memory_order_release); }
private:
    std::vector<float> buf_; size_t cap_ = 0;
    std::atomic<uint64_t> r_{0}, w_{0};
};

enum { CONTENT_UNKNOWN = 0, CONTENT_STEREO = 1, CONTENT_MULTI = 2, CONTENT_SILENT = 3 };
enum { ACT_NONE = 0, ACT_UPMIX = 1, ACT_PASS = 2 };
enum { DEST_NONE = -1, DEST_FILL = 0, DEST_FULL = 1, DEST_PASS = 2 };

struct Worker {
    DWORD pid = 0; std::string key;
    std::thread th;
    std::atomic<bool> stop{false};
    std::atomic<int> status{0};          // 0 starting, 1 running, -1 failed
    std::atomic<int> content{CONTENT_UNKNOWN};
    std::atomic<float> lvl[6];
    std::atomic<int> route{0};           // 0 = app plays on the 5.1 output (Fill), 1 = app routed to the silent sink (Full)
    std::atomic<int> action{ACT_NONE};
    Ring ring;
    ULONGLONG lastActive = 0, created = 0, retireAt = 0;   // control thread only
    // render-thread only
    float gain = 0; int dest = DEST_NONE; bool primed = false;
    DriftResampler rs; DriftControl drift;
    std::atomic<uint64_t> inFrames{0};             // written by the capture thread
    uint64_t outFrames = 0, skipFrames = 0, lastIn = 0, lastOut = 0;  // render thread only (diagnostics)
    Worker() { for (auto& l : lvl) l = -120.f; }
};

struct AppView {
    std::string key, name;
    std::vector<DWORD> pids;
    bool active = false, onTarget = false, onSink = false, media = false, failed = false, upmixing = false;
    ULONGLONG lastSeen = 0, lastActive = 0;
    int content = CONTENT_UNKNOWN, route = -1;
    float level = -120;
    std::string status;
};

// ------------------------------------------------------------------------------------------------
// helpers
// ------------------------------------------------------------------------------------------------
static WAVEFORMATEXTENSIBLE FloatFmt(int ch, int rate, DWORD mask) {
    WAVEFORMATEXTENSIBLE f = {};
    f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE; f.Format.nChannels = (WORD)ch; f.Format.nSamplesPerSec = rate;
    f.Format.wBitsPerSample = 32; f.Format.nBlockAlign = (WORD)(4 * ch); f.Format.nAvgBytesPerSec = rate * 4 * ch;
    f.Format.cbSize = 22; f.Samples.wValidBitsPerSample = 32; f.dwChannelMask = mask;
    f.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return f;
}

static std::wstring DevProp(IMMDevice* d, const PROPERTYKEY& key) {
    ComPtr<IPropertyStore> ps; PROPVARIANT pv; PropVariantInit(&pv); std::wstring n;
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && SUCCEEDED(ps->GetValue(key, &pv)) && pv.vt == VT_LPWSTR) n = pv.pwszVal;
    PropVariantClear(&pv);
    return n;
}

static void DevFormat(IMMDevice* d, int& ch, int& rate) {
    ch = 0; rate = 0;
    ComPtr<IPropertyStore> ps; PROPVARIANT pv; PropVariantInit(&pv);
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && SUCCEEDED(ps->GetValue(kDevFormatKey, &pv)) && pv.vt == VT_BLOB && pv.blob.cbSize >= sizeof(WAVEFORMATEX)) {
        auto* wf = (WAVEFORMATEX*)pv.blob.pBlobData; ch = wf->nChannels; rate = (int)wf->nSamplesPerSec;
    }
    PropVariantClear(&pv);
}

struct ProcEntry { DWORD ppid; std::wstring exe; };
static std::unordered_map<DWORD, ProcEntry> SnapProcs() {
    std::unordered_map<DWORD, ProcEntry> m;
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (h == INVALID_HANDLE_VALUE) return m;
    PROCESSENTRY32W pe = {}; pe.dwSize = sizeof(pe);
    if (Process32FirstW(h, &pe)) do { m[pe.th32ProcessID] = {pe.th32ParentProcessID, LowerW(pe.szExeFile)}; } while (Process32NextW(h, &pe));
    CloseHandle(h);
    return m;
}

// The app an audio-rendering process belongs to: browsers render audio from helper processes of the
// same name, and WebView2-based apps render from msedgewebview2.exe children of the real app.
static std::wstring Identity(DWORD pid, const std::unordered_map<DWORD, ProcEntry>& pm) {
    auto it = pm.find(pid);
    if (it == pm.end()) return L"";
    std::wstring exe = it->second.exe; DWORD cur = pid;
    for (int i = 0; i < 10; i++) {
        auto a = pm.find(cur); if (a == pm.end()) break;
        auto b = pm.find(a->second.ppid); if (b == pm.end() || b->second.exe != exe || a->second.ppid == cur) break;
        cur = a->second.ppid;
    }
    if (exe == L"msedgewebview2.exe") {
        auto a = pm.find(cur);
        if (a != pm.end()) { auto b = pm.find(a->second.ppid); if (b != pm.end() && b->second.exe != L"explorer.exe" && b->second.exe != L"svchost.exe") return b->second.exe; }
    }
    return exe;
}

static bool IsMedia(const std::string& k) {
    static const char* kMedia[] = {"msedge", "chrome", "firefox", "brave", "opera", "vivaldi", "crunchyroll", "spotify", "vlc", "mpc-hc", "mpc-be",
                                   "mpv", "potplayer", "wmplayer", "microsoft.media.player", "video.ui", "music.ui", "netflix", "wwahost", "primevideo",
                                   "amazonmusic", "disney", "plex", "kodi", "jellyfin", "foobar2000", "musicbee", "aimp", "itunes", "applemusic", "tidal", "deezer"};
    for (auto m : kMedia) if (k.find(m) != std::string::npos) return true;
    return false;
}

static std::string FriendlyName(const std::string& k) {
    static const std::pair<const char*, const char*> kNames[] = {
        {"msedge.exe", "Microsoft Edge"}, {"chrome.exe", "Google Chrome"}, {"firefox.exe", "Firefox"}, {"brave.exe", "Brave"},
        {"opera.exe", "Opera"}, {"vivaldi.exe", "Vivaldi"}, {"spotify.exe", "Spotify"}, {"vlc.exe", "VLC media player"},
        {"mpv.exe", "mpv"}, {"discord.exe", "Discord"}, {"ms-teams.exe", "Microsoft Teams"}, {"zoom.exe", "Zoom"},
        {"microsoft.media.player.exe", "Media Player"}, {"steam.exe", "Steam"}, {"steamwebhelper.exe", "Steam"}};
    for (auto& n : kNames) if (k == n.first) return n.second;
    if (k.find("crunchyroll") != std::string::npos) return "Crunchyroll";
    std::string s = k; if (s.size() > 4 && s.substr(s.size() - 4) == ".exe") s = s.substr(0, s.size() - 4);
    if (!s.empty()) s[0] = (char)toupper((unsigned char)s[0]);
    return s;
}

static double ClockSeconds() { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return (double)c.QuadPart / f.QuadPart; }

static float ToDb(float lin) { return lin > 1e-6f ? 20.f * log10f(lin) : -120.f; }

class ActivateHandler : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler> {
public:
    HANDLE evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HRESULT result = E_FAIL;
    ComPtr<IAudioClient> client;
    ~ActivateHandler() { CloseHandle(evt); }
    STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT hrAct = E_FAIL; ComPtr<IUnknown> unk;
        HRESULT h = op->GetActivateResult(&hrAct, &unk);
        if (SUCCEEDED(h) && SUCCEEDED(hrAct)) result = unk.As(&client); else result = FAILED(h) ? h : hrAct;
        SetEvent(evt);
        return S_OK;
    }
};

struct ThreadAudioSetup {
    HANDLE av = nullptr;
    ThreadAudioSetup(bool mmcss) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
        _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
        if (mmcss) { DWORD ti = 0; av = AvSetMmThreadCharacteristicsW(L"Pro Audio", &ti); }
    }
    ~ThreadAudioSetup() { if (av) AvRevertMmThreadCharacteristics(av); CoUninitialize(); }
};

// ------------------------------------------------------------------------------------------------
// Per-app capture thread (process loopback, read-only)
// ------------------------------------------------------------------------------------------------
static void CaptureMain(Worker* w) {
    ThreadAudioSetup ts(true);
    AUDIOCLIENT_ACTIVATION_PARAMS ap = {};
    ap.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    ap.ProcessLoopbackParams.TargetProcessId = w->pid;
    ap.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT pv = {}; pv.vt = VT_BLOB; pv.blob.cbSize = sizeof(ap); pv.blob.pBlobData = (BYTE*)&ap;
    auto h = Microsoft::WRL::Make<ActivateHandler>();
    ComPtr<IActivateAudioInterfaceAsyncOperation> op;
    HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &pv, h.Get(), &op);
    if (SUCCEEDED(hr)) { WaitForSingleObject(h->evt, 5000); hr = h->result; }
    if (FAILED(hr) || !h->client) { Log("capture: activate failed for pid %lu (%s): %08x", w->pid, w->key.c_str(), (unsigned)hr); w->status = -1; return; }
    ComPtr<IAudioClient> ac = h->client;
    int chans = 6;
    auto f = FloatFmt(6, kRate, 0x3F);
    hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM, 200000, 0, (WAVEFORMATEX*)&f, nullptr);
    if (FAILED(hr)) {
        // fall back to stereo capture (no multichannel detection)
        ac.Reset();
        auto h2 = Microsoft::WRL::Make<ActivateHandler>(); ComPtr<IActivateAudioInterfaceAsyncOperation> op2;
        if (SUCCEEDED(ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &pv, h2.Get(), &op2))) { WaitForSingleObject(h2->evt, 5000); ac = h2->client; }
        chans = 2; f = FloatFmt(2, kRate, 0x3);
        hr = ac ? ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM, 200000, 0, (WAVEFORMATEX*)&f, nullptr) : E_FAIL;
        if (FAILED(hr)) { Log("capture: initialize failed for pid %lu: %08x", w->pid, (unsigned)hr); w->status = -1; return; }
    }
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ac->SetEventHandle(ev);
    ComPtr<IAudioCaptureClient> cc;
    if (FAILED(ac->GetService(IID_PPV_ARGS(&cc))) || FAILED(ac->Start())) { w->status = -1; CloseHandle(ev); return; }
    w->status = 1;
    Log("capture: started pid %lu (%s), %d ch", w->pid, w->key.c_str(), chans);

    std::vector<float> st(6 * kMaxBlock);
    double acc[6] = {}; size_t win = 0;
    int multiWins = 0, stereoWins = 0;
    while (!w->stop.load()) {
        WaitForSingleObject(ev, 100);
        UINT32 pk = 0;
        while (SUCCEEDED(hr = cc->GetNextPacketSize(&pk)) && pk) {
            BYTE* p; UINT32 n; DWORD fl;
            if (FAILED(cc->GetBuffer(&p, &n, &fl, nullptr, nullptr))) break;
            const float* s = (const float*)p;
            bool silent = (fl & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
            for (UINT32 off = 0; off < n; off += kMaxBlock) {
                UINT32 m = std::min<UINT32>(kMaxBlock, n - off);
                for (UINT32 i = 0; i < m; i++) {
                    const float* fr = s + (size_t)(off + i) * chans;
                    float* d = &st[6 * (size_t)i];
                    for (int c = 0; c < 6; c++) {
                        // a single NaN from an app would otherwise stay in the filters forever
                        float v = silent || c >= chans || !Finite(fr[c]) ? 0.f : std::max(-4.f, std::min(4.f, fr[c]));
                        d[c] = v; acc[c] += (double)v * v;
                    }
                }
                w->ring.write(st.data(), m);
            }
            win += n; w->inFrames += n;
            cc->ReleaseBuffer(n);
            if (win >= 4800) { // 100 ms analysis window
                float rms[6];
                for (int c = 0; c < 6; c++) { rms[c] = c < chans ? (float)sqrt(acc[c] / win) : 0.f; w->lvl[c] = ToDb(rms[c]); acc[c] = 0; }
                win = 0;
                float front = std::max(rms[0], rms[1]), surr = 0;
                for (int c = 2; c < 6; c++) surr = std::max(surr, rms[c]);
                if (surr > 1e-3f && surr > front * 0.01f) { multiWins++; stereoWins = 0; }
                else if (front > 1e-4f) { stereoWins++; multiWins = 0; }
                int cur = w->content.load();
                if (multiWins >= 2) w->content = CONTENT_MULTI;
                else if (cur == CONTENT_MULTI && stereoWins >= 40) w->content = CONTENT_STEREO;
                else if (cur == CONTENT_UNKNOWN && stereoWins >= 2) w->content = CONTENT_STEREO;
            }
        }
        if (hr == AUDCLNT_E_DEVICE_INVALIDATED) { Log("capture: invalidated pid %lu", w->pid); break; }
    }
    ac->Stop();
    CloseHandle(ev);
    if (w->status == 1 && !w->stop.load()) w->status = -1;
    Log("capture: stopped pid %lu", w->pid);
}

// ------------------------------------------------------------------------------------------------
// Engine
// ------------------------------------------------------------------------------------------------
Engine::Engine() {
    for (int i = 0; i < 6; i++) { rmsDb_[i] = pkDb_[i] = oursDb_[i] = -120.f; }
    spec_.assign(6 * kBands, -120.f);
}
Engine::~Engine() { Stop(); }

bool Engine::Start(const Settings& s) {
    { std::lock_guard<std::mutex> lk(sm_); s_ = s; }
    stop_ = false;
    control_ = std::thread([this] { ControlMain(); });
    return true;
}

void Engine::Stop() {
    if (!control_.joinable()) return;
    stop_ = true;
    control_.join();
}

void Engine::Changed(bool persist) {
    stateVersion++;
    if (persist && onSettingsChanged) onSettingsChanged();
}

void Engine::SetMode(int m) { { std::lock_guard<std::mutex> lk(sm_); s_.mode = std::max(0, std::min(2, m)); } kick_ = true; Changed(true); }
int Engine::Mode() { std::lock_guard<std::mutex> lk(sm_); return s_.mode; }
// Built-in or saved preset by id. Call with sm_ held (or on a private copy of the settings).
static const float* PresetValues(const Settings& s, const std::string& id, std::string* name = nullptr) {
    if (const Preset* p = FindPreset(id.c_str())) { if (name) *name = p->name; return p->v; }
    for (auto& u : s.userPresets) if (u.id == id) { if (name) *name = u.name; return u.v; }
    return nullptr;
}
bool Engine::ApplyPreset(const std::string& id) {
    {
        std::lock_guard<std::mutex> lk(sm_);
        const float* v = PresetValues(s_, id); if (!v) return false;
        memcpy(s_.params, v, sizeof(s_.params)); s_.preset = id;
    }
    paramVer_++; Changed(true); return true;
}
bool Engine::SavePreset(const std::string& raw) {
    std::string name;
    for (char c : raw) if ((unsigned char)c >= 0x20 && c != '|') name += c;
    while (!name.empty() && name.back() == ' ') name.pop_back();
    name.erase(0, std::min(name.size(), name.find_first_not_of(' ')));
    if (name.empty() || name.size() > 120) return false;
    {
        std::lock_guard<std::mutex> lk(sm_);
        for (auto& p : kPresets) if (Lower(p.name) == Lower(name)) return false;   // built-ins stay as they are
        UserPreset* u = nullptr;
        for (auto& x : s_.userPresets) if (Lower(x.name) == Lower(name)) u = &x;
        if (!u) {
            if (s_.userPresets.size() >= kMaxUserPresets) return false;
            int n = 1; while (PresetValues(s_, "user" + std::to_string(n))) n++;
            s_.userPresets.push_back({}); u = &s_.userPresets.back(); u->id = "user" + std::to_string(n);
        }
        u->name = name; memcpy(u->v, s_.params, sizeof(u->v)); s_.preset = u->id;
    }
    Changed(true); return true;
}
bool Engine::DeletePreset(const std::string& id) {
    {
        std::lock_guard<std::mutex> lk(sm_);
        auto& v = s_.userPresets;
        auto it = std::find_if(v.begin(), v.end(), [&](const UserPreset& u) { return u.id == id; });
        if (it == v.end()) return false;
        v.erase(it);
        if (s_.preset == id) { s_.preset = kPresets[0].id; memcpy(s_.params, kPresets[0].v, sizeof(s_.params)); }
    }
    paramVer_++; Changed(true); return true;
}
void Engine::SetParam(int id, float v) {
    if (id < 0 || id >= P_COUNT) return;
    { std::lock_guard<std::mutex> lk(sm_); s_.params[id] = ClampParam(id, v); }
    paramVer_++; Changed(true);
}
bool Engine::SetRule(const std::string& key, int rule) {
    if (key.empty() || key.size() > 260 || rule < RULE_DEFAULT || rule > RULE_OFF) return false;
    for (char c : key) if ((unsigned char)c < 0x20 || c == '=') return false;   // would corrupt settings.ini
    { std::lock_guard<std::mutex> lk(sm_); if (rule == RULE_DEFAULT) s_.rules.erase(key); else s_.rules[key] = rule; }
    kick_ = true; Changed(true); return true;
}
void Engine::SetBypass(bool b) { bypass_ = b; Changed(false); }
void Engine::SetViewers(int n) {
    // Last dashboard gone: a compare button held at that moment would never be released.
    if (viewers_.exchange(n) > 0 && n == 0) { if (bypass_) SetBypass(false); DemoStop(); }
}
void Engine::SpeakerTest(int ch) {
    if (ch < 0 || ch > 5) { testCh_ = -1; testUntil_ = 0; return; }
    if (demoLive_.load()) return;
    testCh_ = ch; testUntil_ = GetTickCount64() + 2000;
}

// ------------------------------------------------------------------------------------------------
// Surround demo. The files are read and converted here, on the calling dashboard thread; the render
// thread only gets a finished player. The rest of our output is faded out while the demo plays.
// ------------------------------------------------------------------------------------------------
std::shared_ptr<const demo::Show> Engine::DemoShow(bool reload, std::string& err) {
    std::lock_guard<std::mutex> lk(demoLoadM_);
    if (reload || !demoShow_) {
        auto sh = std::make_shared<demo::Show>(); ULONGLONG t0 = GetTickCount64();
        demoShow_.reset();
        if (!demo::LoadShow(demoDir_, kRate, *sh, err)) { Log("demo: %s", err.c_str()); return nullptr; }
        Log("demo: loaded %zu objects, %zu sounds in %llu ms", sh->score.objects.size(), sh->clips.size(), GetTickCount64() - t0);
        demoShow_ = sh;
    }
    demoUsed_ = GetTickCount64();
    return demoShow_;
}
std::string Engine::DemoStart(bool free) {
    std::string err; auto show = DemoShow(false, err);
    if (!show) return err;
    if (free && show->score.free.empty()) return "This demo has no sounds to move";
    Settings s; { std::lock_guard<std::mutex> lk(sm_); if (!haveTarget_) return "No 5.1 output was found"; s = s_; }
    auto p = std::make_unique<demo::Player>(show, s.room, s.params[P_SUBLOW], s.params[P_SUBPOL] >= 0.5f, free);
    for (int i = 0; i < 60; i++) {          // a previous run may still be fading out
        {
            std::lock_guard<std::mutex> lk(dm_);
            if (!demoLive_.load()) {
                ULONGLONG now = GetTickCount64();
                if (testUntil_ > now + 50) testUntil_ = now + 50;      // a running speaker test ends with its own fade
                demoPlayer_ = std::move(p); demoStarted_ = now; demoMoved_ = now; demoFree_ = free; demoStopping_ = false;
                demoT0_ = 0; demoWhy_ = 0; demoLenS_ = free ? 0.f : (float)show->score.length; demoRun_++;
                demoLive_ = demoPlayer_.get();
                Log("demo: %s", free ? "your turn started" : "started");
                return "";
            }
            demoPlayer_->stop(); demoStopping_ = true;
        }
        Sleep(10);
    }
    return "The demo is still ending, try again";
}
void Engine::DemoStop() { std::lock_guard<std::mutex> lk(dm_); if (demoLive_.load()) { demoPlayer_->stop(); demoStopping_ = true; } }
void Engine::DemoMove(float x, float y, int sel) {
    std::lock_guard<std::mutex> lk(dm_);
    if (demoLive_.load() && demoFree_) { demoPlayer_->move(x, y, sel); demoMoved_ = GetTickCount64(); }
}
// Control thread, before the output goes away or changes: fade out, then let go of the player.
void Engine::DemoEnd(int why) {
    if (!demoLive_.load()) return;
    DemoStop(); if (why) demoWhy_ = why;
    for (int i = 0; i < 40 && demoLive_.load() && renderRun_ && !renderFailed_; i++) Sleep(10);
}
void Engine::DemoTick(ULONGLONG now) {             // now may be a little older than the times set by the dashboard threads
    if (demoLive_.load() && demoT0_ == 0 && now > demoStarted_ + 5000) {      // the output never started
        if (render_.joinable()) { renderRun_ = false; render_.join(); }
        demoWhy_ = 2; demoLive_ = nullptr;
    }
    std::unique_lock<std::mutex> lk(dm_, std::try_to_lock);
    if (lk.owns_lock()) {
        if (demoLive_.load()) {
            // "Your turn" lives only as long as the dashboard keeps reporting the position
            if (demoFree_ && now > demoMoved_ + 5000 && !demoStopping_) { demoPlayer_->stop(); demoStopping_ = true; }
        } else if (demoPlayer_) { Log("demo: ended after %.1f s", demoPlayer_->seconds()); demoPlayer_.reset(); }
        lk.unlock();
    }
    std::unique_lock<std::mutex> ll(demoLoadM_, std::try_to_lock);
    if (ll.owns_lock() && demoShow_ && !demoLive_.load() && now > demoUsed_ + 120000) demoShow_.reset();   // free the sounds
}
std::string Engine::DemoJson() {
    std::string err; auto show = DemoShow(!demoLive_.load(), err);     // read again, so changed files are picked up
    if (!show) return "{\"error\":" + JStr(err) + "}";
    const demo::Score& sc = show->score; const RoomComp rc = ComputeRoom(GetSettings().room, false);
    auto object = [&](const demo::Object& o) {
        std::string j = "{\"id\":" + JStr(o.id) + ",\"name\":" + JStr(o.name) + ",\"look\":" + JStr(o.look) + ",\"color\":" + JStr("#" + o.color) + ",\"start\":" + JNum(o.start, 3) + ",\"len\":" + JNum(o.length, 3) +
                        ",\"loop\":" + (o.loop ? "true" : "false") + ",\"gain\":" + JNum(o.gain, 1) + ",\"main\":" + JNum(o.main, 1) + ",\"env\":" + JStr(o.env) + ",\"keys\":[";
        const auto keys = demo::Resolve(o.keys, rc.angle);
        for (size_t i = 0; i < keys.size(); i++) {         // [time, jump, value, slope, value, slope, ...]
            auto& k = keys[i]; j += (i ? ",[" : "[") + JNum(k.t, 3) + (k.jump ? ",1" : ",0");
            for (int c = 0; c < demo::K_COUNT; c++) j += "," + JNum(k.v[c], 3) + "," + JNum(k.m[c], 4);
            j += "]";
        }
        return j + "]}";
    };
    std::string j = "{\"length\":" + JNum(sc.length, 3) + ",\"credit\":" + JStr(sc.credit) + ",\"envStep\":" + JNum(demo::kEnvStep, 3) + ",\"objects\":[";
    for (size_t i = 0; i < sc.objects.size(); i++) j += (i ? "," : "") + object(sc.objects[i]);
    j += "],\"free\":[";
    for (size_t i = 0; i < sc.free.size(); i++) j += (i ? "," : "") + object(sc.free[i]);
    j += "],\"texts\":[";
    for (size_t i = 0; i < sc.texts.size(); i++) { auto& t = sc.texts[i]; j += (i ? ",{" : "{") + std::string("\"from\":") + JNum(t.from, 3) + ",\"to\":" + JNum(t.to, 3) + ",\"big\":" + (t.big ? "true" : "false") + ",\"line\":" + JStr(t.line) + ",\"sub\":" + JStr(t.sub) + "}"; }
    j += "],\"speakers\":[";
    for (size_t i = 0; i < sc.speakers.size(); i++) { auto& t = sc.speakers[i]; j += (i ? ",{" : "{") + std::string("\"from\":") + JNum(t.from, 3) + ",\"to\":" + JNum(t.to, 3) + ",\"ch\":" + std::to_string(t.ch) + "}"; }
    return j + "]}";
}
void Engine::SetTarget(const std::wstring& id) { { std::lock_guard<std::mutex> lk(sm_); s_.targetId = id; s_.targetMatch.clear(); } kick_ = true; Changed(true); }
void Engine::SetSink(const std::wstring& id) { { std::lock_guard<std::mutex> lk(sm_); s_.sinkId = id; s_.sinkMatch.clear(); } kick_ = true; Changed(true); }
void Engine::SetRoom(const RoomLayout& r) {
    { std::lock_guard<std::mutex> lk(sm_); s_.room = r; s_.room.Clamp(); }
    roomVer_++; Changed(true);   // no rescan: only the render thread's compensation changes
}
void Engine::ResetRoom() { SetRoom(RoomLayout()); }
Settings Engine::GetSettings() { std::lock_guard<std::mutex> lk(sm_); return s_; }
int Engine::UpmixingCount() { std::lock_guard<std::mutex> lk(sm_); int n = 0; for (auto& a : apps_) if (a.second->upmixing) n++; return n; }
std::string Engine::PresetName() {
    std::lock_guard<std::mutex> lk(sm_);
    std::string name; const float* v = PresetValues(s_, s_.preset, &name);
    if (!v) return "Custom";
    return name + (memcmp(v, s_.params, sizeof(s_.params)) != 0 ? " (edited)" : "");
}

static bool EligibleFor(const std::string& key, int mode, const std::map<std::string, int>& rules) {
    if (mode == MODE_OFF) return false;
    auto it = rules.find(key);
    int r = it == rules.end() ? RULE_DEFAULT : it->second;
    if (r == RULE_ON) return true;
    if (r == RULE_OFF) return false;
    return mode == MODE_ALWAYS || IsMedia(key);
}
bool Engine::Eligible(const std::string& key) { std::lock_guard<std::mutex> lk(sm_); return EligibleFor(key, s_.mode, s_.rules); }

void Engine::StopWorker(const std::shared_ptr<Worker>& w) {
    {
        std::lock_guard<std::mutex> lk(wm_);
        workers_.erase(std::remove(workers_.begin(), workers_.end(), w), workers_.end());
    }
    w->stop = true;
    if (w->th.joinable()) w->th.join();
}

struct SessRow { DWORD pid; bool active; float peak[8]; UINT mch; int dev; };

static void ListSessions(IMMDevice* d, int devIdx, std::vector<SessRow>& out) {
    ComPtr<IAudioSessionManager2> sm;
    if (FAILED(d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &sm))) return;
    ComPtr<IAudioSessionEnumerator> se;
    if (FAILED(sm->GetSessionEnumerator(&se))) return;
    int n = 0; se->GetCount(&n);
    for (int i = 0; i < n; i++) {
        ComPtr<IAudioSessionControl> sc; if (FAILED(se->GetSession(i, &sc))) continue;
        ComPtr<IAudioSessionControl2> sc2; if (FAILED(sc.As(&sc2))) continue;
        if (sc2->IsSystemSoundsSession() == S_OK) continue;
        SessRow r = {}; r.dev = devIdx;
        sc2->GetProcessId(&r.pid);
        AudioSessionState st = AudioSessionStateInactive; sc->GetState(&st);
        r.active = st == AudioSessionStateActive;
        ComPtr<IAudioMeterInformation> mi;
        if (SUCCEEDED(sc.As(&mi))) { mi->GetMeteringChannelCount(&r.mch); if (r.mch > 8) r.mch = 8; if (r.mch) mi->GetChannelsPeakValues(r.mch, r.peak); }
        if (r.pid) out.push_back(r);
    }
}

void Engine::Scan(bool devicesToo) {
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return;
    Settings cfg; { std::lock_guard<std::mutex> lk(sm_); cfg = s_; }

    if (devicesToo) {
        std::vector<DevInfo> devs;
        std::wstring defId;
        { ComPtr<IMMDevice> dd; if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dd))) { LPWSTR id = nullptr; dd->GetId(&id); if (id) { defId = id; CoTaskMemFree(id); } } }
        ComPtr<IMMDeviceCollection> col;
        if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col))) {
            UINT n = 0; col->GetCount(&n);
            for (UINT i = 0; i < n; i++) {
                ComPtr<IMMDevice> d; if (FAILED(col->Item(i, &d))) continue;
                DevInfo di; LPWSTR id = nullptr; d->GetId(&id); if (id) { di.id = id; CoTaskMemFree(id); }
                di.name = DevProp(d.Get(), PKEY_Device_FriendlyName);
                DevFormat(d.Get(), di.channels, di.rate);
                di.isDefault = di.id == defId;
                devs.push_back(di);
            }
        }
        DevInfo tgt, snk; bool ht = false, hs = false;
        auto byId = [&](const std::wstring& id, DevInfo& out) { for (auto& d : devs) if (d.id == id) { out = d; return true; } return false; };
        auto byName = [&](const std::wstring& m, DevInfo& out) { for (auto& d : devs) if (LowerW(d.name).find(LowerW(m)) != std::wstring::npos) { out = d; return true; } return false; };
        if (!cfg.targetMatch.empty()) ht = byName(cfg.targetMatch, tgt);
        if (!ht && !cfg.targetId.empty()) ht = byId(cfg.targetId, tgt);
        if (!ht) { for (auto& d : devs) if (d.isDefault && d.channels >= 6) { tgt = d; ht = true; } }
        if (!ht) { for (auto& d : devs) if (d.channels >= 6) { tgt = d; ht = true; break; } }
        if (!cfg.sinkMatch.empty()) hs = byName(cfg.sinkMatch, snk);
        if (!hs && !cfg.sinkId.empty()) hs = byId(cfg.sinkId, snk);
        if (!hs) hs = byName(L"Steam Streaming Speakers", snk);
        if (hs && ht && snk.id == tgt.id && !cfg.sinkTest) hs = false;
        std::lock_guard<std::mutex> lk(sm_);
        if (ht != haveTarget_ || tgt.id != target_.id || hs != haveSink_ || snk.id != sink_.id || snk.isDefault != sink_.isDefault) stateVersion++;
        devices_ = devs; target_ = tgt; sink_ = snk; haveTarget_ = ht; haveSink_ = hs;
    }

    DevInfo tgt, snk; bool ht, hs;
    { std::lock_guard<std::mutex> lk(sm_); tgt = target_; snk = sink_; ht = haveTarget_; hs = haveSink_; }

    std::vector<SessRow> rows;
    if (ht) { ComPtr<IMMDevice> d; if (SUCCEEDED(en->GetDevice(tgt.id.c_str(), &d))) ListSessions(d.Get(), 0, rows); }
    if (hs) { ComPtr<IMMDevice> d; if (SUCCEEDED(en->GetDevice(snk.id.c_str(), &d))) ListSessions(d.Get(), 1, rows); }

    auto procs = SnapProcs();
    const DWORD self = GetCurrentProcessId();
    ULONGLONG now = GetTickCount64();

    // aggregate sessions per process
    struct PidInfo { std::string key; bool active = false, onTarget = false, onSink = false; float peak = 0; int content = CONTENT_UNKNOWN; };
    std::map<DWORD, PidInfo> pids;
    for (auto& r : rows) {
        if (r.pid == self || procs.find(r.pid) == procs.end()) continue;
        auto& pi = pids[r.pid];
        if (pi.key.empty()) pi.key = W2U(Identity(r.pid, procs));
        if (r.active) { pi.active = true; if (r.dev == 0) pi.onTarget = true; else pi.onSink = true; }
        else if (!pi.active) { if (r.dev == 0) pi.onTarget = true; else pi.onSink = true; }
        float front = 0, surr = 0;
        for (UINT c = 0; c < r.mch; c++) { if (c < 2) front = std::max(front, r.peak[c]); else surr = std::max(surr, r.peak[c]); }
        pi.peak = std::max(pi.peak, std::max(front, surr));
        if (r.active && r.dev == 0) {
            if (surr > 0.001f && r.mch >= 3) pi.content = CONTENT_MULTI;
            else if (front > 0.001f && pi.content != CONTENT_MULTI) pi.content = CONTENT_STEREO;
        }
    }

    // workers: create / retire
    std::vector<std::shared_ptr<Worker>> current;
    { std::lock_guard<std::mutex> lk(wm_); current = workers_; }
    std::map<DWORD, std::shared_ptr<Worker>> byPid;
    for (auto& w : current) byPid[w->pid] = w;

    for (auto it = failedPids_.begin(); it != failedPids_.end();) { if (now - it->second > 15000) it = failedPids_.erase(it); else ++it; }

    // Process loopback captures a whole process tree. If an app and one of its child processes both
    // play sound, the app's capture already contains the child: capturing both would double it.
    std::map<DWORD, DWORD> coveredBy;
    auto wants = [&](const PidInfo& pi) { return (pi.active && EligibleFor(pi.key, cfg.mode, cfg.rules)) || pi.onSink; };
    for (auto& kv : pids) {
        DWORD cur = kv.first;
        for (int i = 0; i < 10; i++) {
            auto a = procs.find(cur); if (a == procs.end() || a->second.ppid == cur) break;
            cur = a->second.ppid;
            auto b = pids.find(cur);
            if (b != pids.end() && !b->second.key.empty() && b->second.onSink == kv.second.onSink && (byPid.count(cur) || wants(b->second)) && !failedPids_.count(cur)) coveredBy[kv.first] = cur;
        }
    }
    for (auto& kv : coveredBy) if (pids[kv.first].active && !pids[kv.second].active) pids[kv.second].active = true;

    for (auto& kv : pids) {
        DWORD pid = kv.first; auto& pi = kv.second;
        if (pi.key.empty() || coveredBy.count(pid)) continue;
        bool eligible = EligibleFor(pi.key, cfg.mode, cfg.rules);
        // Apps routed to the silent sink are captured even while paused: without us they are inaudible.
        bool need = (pi.active && eligible) || pi.onSink;
        auto wit = byPid.find(pid);
        if (wit != byPid.end()) {
            if (pi.active) wit->second->lastActive = now;
            continue;
        }
        if (need && !failedPids_.count(pid)) {
            auto w = std::make_shared<Worker>();
            w->pid = pid; w->key = pi.key; w->ring.init(kRate); w->rs.init(kMaxBlock); w->lastActive = now; w->created = now;
            Worker* raw = w.get();
            w->th = std::thread([raw] { CaptureMain(raw); });
            { std::lock_guard<std::mutex> lk(wm_); workers_.push_back(w); }
            byPid[pid] = w;
        }
    }
    for (auto& kv : byPid) {
        auto& w = kv.second;
        auto pit = pids.find(kv.first);
        bool alive = procs.count(kv.first) > 0;
        bool eligible = pit != pids.end() && EligibleFor(w->key, cfg.mode, cfg.rules);
        bool onSink = pit != pids.end() && pit->second.onSink;
        bool idleTooLong = !onSink && now - w->lastActive > 6000;
        if (!alive || w->status == -1) {
            if (w->status == -1) failedPids_[kv.first] = now;
            StopWorker(w);
            continue;
        }
        if (pit == pids.end() || (!eligible && !onSink) || idleTooLong || coveredBy.count(kv.first)) {
            // fade out first (the render thread ramps to silence), stop on a later pass
            w->action = ACT_NONE;
            if (!w->retireAt) { w->retireAt = now; retiring_ = true; }
            else if (now - w->retireAt >= 60) StopWorker(w);
            continue;
        }
        w->retireAt = 0;
        int route = onSink ? 1 : 0;
        int content = w->content.load();
        int action;
        if (route == 1) action = (eligible && content != CONTENT_MULTI) ? ACT_UPMIX : ACT_PASS;
        else action = (eligible && content == CONTENT_STEREO) ? ACT_UPMIX : ACT_NONE;
        w->route = route; w->action = action;
    }

    // app views for the dashboard
    {
        std::vector<std::shared_ptr<Worker>> ws; { std::lock_guard<std::mutex> lk(wm_); ws = workers_; }
        std::lock_guard<std::mutex> lk(sm_);
        for (auto& a : apps_) { a.second->pids.clear(); a.second->active = false; a.second->onTarget = a.second->onSink = false; a.second->upmixing = a.second->failed = false; a.second->level = -120; }
        for (auto& kv : pids) {
            auto& pi = kv.second; if (pi.key.empty()) continue;
            auto& ap = apps_[pi.key];
            if (!ap) { ap = std::make_shared<AppView>(); ap->key = pi.key; ap->name = FriendlyName(pi.key); ap->media = IsMedia(pi.key); }
            ap->pids.push_back(kv.first);
            ap->lastSeen = now;
            if (pi.active) { ap->active = true; ap->lastActive = now; }
            ap->onTarget |= pi.onTarget; ap->onSink |= pi.onSink;
            ap->level = std::max(ap->level, ToDb(pi.peak));
            ap->content = pi.content != CONTENT_UNKNOWN ? pi.content : ap->content;
            ap->failed |= failedPids_.count(kv.first) > 0;
        }
        for (auto& w : ws) {
            auto it = apps_.find(w->key); if (it == apps_.end()) continue;
            auto& ap = it->second;
            int c = w->content.load(); if (c != CONTENT_UNKNOWN) ap->content = c;
            if (w->action == ACT_UPMIX && w->status == 1) ap->upmixing = true;
            ap->route = w->route;
            float lv = std::max(w->lvl[0].load(), w->lvl[1].load()); ap->level = std::max(ap->level, lv);
        }
        for (auto& c : coveredBy) {
            auto child = apps_.find(pids[c.first].key), parent = apps_.find(pids[c.second].key);
            if (child != apps_.end() && parent != apps_.end() && parent->second->upmixing && pids[c.first].active) child->second->upmixing = true;
        }
        for (auto it = apps_.begin(); it != apps_.end();) { if (now - it->second->lastSeen > 10 * 60 * 1000) it = apps_.erase(it); else ++it; }
        for (auto& a : apps_) {
            auto& ap = *a.second;
            bool eligible = EligibleFor(ap.key, s_.mode, s_.rules);
            if (!ap.active && ap.pids.empty()) ap.status = "Not playing";
            else if (ap.failed) ap.status = "Capture failed";
            else if (ap.upmixing) ap.status = ap.onSink ? "Upmixing (Full)" : "Fill: rears + sub";
            else if (ap.onSink) ap.status = s_.mode == MODE_OFF ? "Passthrough (upmix off)" : (ap.content == CONTENT_MULTI ? "Passthrough (multichannel)" : "Passthrough");
            else if (!ap.active) ap.status = "Paused";
            else if (ap.content == CONTENT_MULTI) ap.status = "Native multichannel - left as is";
            else if (!eligible) ap.status = s_.mode == MODE_OFF ? "Upmix is off" : "Not upmixed (rule)";
            else ap.status = "Starting";
        }
    }
    stateVersion++;
}

void Engine::EnsureRender(bool want) {
    std::wstring tid; bool ht;
    { std::lock_guard<std::mutex> lk(sm_); tid = target_.id; ht = haveTarget_; }
    bool running = render_.joinable();
    if (running && (renderFailed_ || !want || !ht || tid != renderDevId_)) {
        DemoEnd(1);
        renderRun_ = false; render_.join(); running = false;
        demoLive_ = nullptr;               // no render thread now, so nobody else uses the player
        if (renderFailed_) { renderFailed_ = false; Log("render: restarting after failure"); }
    }
    if (!running && want && ht) {
        renderDevId_ = tid; renderRun_ = true; renderFailed_ = false;
        render_ = std::thread([this] { RenderMain(); });
    }
}

void Engine::EnsureMonitor(bool want) {
    std::wstring tid; bool ht;
    { std::lock_guard<std::mutex> lk(sm_); tid = target_.id; ht = haveTarget_; }
    bool running = monitor_.joinable();
    if (running && (monitorFailed_ || !want || !ht || tid != monitorDevId_)) {
        monitorRun_ = false; monitor_.join(); running = false; monitorFailed_ = false;
    }
    if (!running && want && ht) {
        monitorDevId_ = tid; monitorRun_ = true; monitorFailed_ = false;
        monitor_ = std::thread([this] { MonitorMain(); });
    }
}

// Apps are captured before the volume of the silent output is applied. When that output is the Windows
// default, the volume keys and the taskbar slider control it and would change nothing audible, so its
// volume and mute are applied to our Full-mode sound instead. When another output is the default, the
// slider belongs to that output and Full mode is left alone.
// The volume is only ever changed when the user moves the slider or presses mute in the dashboard.
void Engine::SetVolume(float v) { if (Finite(v)) volReq_ = std::max(0.f, std::min(1.f, v)); }
void Engine::SetMute(bool m) { muteReq_ = m ? 1 : 0; }
void Engine::FollowSinkVolume(IMMDeviceEnumerator* en) {
    std::wstring id; bool follow = false;
    {
        std::lock_guard<std::mutex> lk(sm_);
        if (haveSink_ && (sink_.isDefault || s_.sinkTest)) { id = sink_.id; follow = true; }
        else if (haveTarget_) id = target_.id;
    }
    if (id != volDevId_) { vol_.Reset(); volDevId_ = id; volReq_ = -1.f; muteReq_ = -1; stateVersion++; }
    if (volFollow_.exchange(follow) != follow) stateVersion++;
    if (!follow) sinkGain_ = 1.f;
    if (id.empty() || !en) { winVol_ = -1.f; return; }
    if (!vol_) { ComPtr<IMMDevice> d; if (FAILED(en->GetDevice(id.c_str(), &d)) || FAILED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, &vol_))) return; }
    float rv = volReq_.exchange(-1.f); int rm = muteReq_.exchange(-1);
    if (rv >= 0.f) vol_->SetMasterVolumeLevelScalar(rv, nullptr);
    if (rm >= 0) vol_->SetMute(rm, nullptr);
    float db = 0, pos = 0; BOOL mute = FALSE;
    if (FAILED(vol_->GetMasterVolumeLevel(&db)) || FAILED(vol_->GetMasterVolumeLevelScalar(&pos)) || FAILED(vol_->GetMute(&mute))) { vol_.Reset(); return; }   // keep the last level
    if (follow) sinkGain_ = mute || pos <= 0.f ? 0.f : DbToLin(std::min(0.f, db));
    bool m = mute != FALSE, changed = fabsf(winVol_.exchange(pos) - pos) > 1e-4f;
    if (winMute_.exchange(m) != m || changed) stateVersion++;
}

void Engine::ControlMain() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Log("engine: started");
    ComPtr<IMMDeviceEnumerator> volEnum; CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&volEnum));
    ULONGLONG nextScan = 0, nextDev = 0, lastWanted = 0, lastViewed = 0;
    while (!stop_) {
        ULONGLONG now = GetTickCount64();
        bool kicked = kick_.exchange(false);
        if (now >= nextScan || kicked) {
            bool dev = now >= nextDev || kicked;
            Scan(dev);
            bool busy; { std::lock_guard<std::mutex> lk(wm_); busy = !workers_.empty(); }
            // off, nothing routed and nobody watching: look less often
            nextScan = now + (busy || viewers_ > 0 || Mode() != MODE_OFF ? 1000 : 3000); if (dev) nextDev = now + 3000;
            if (retiring_) { retiring_ = false; nextScan = now + 100; }
        }
        FollowSinkVolume(volEnum.Get());       // before the output starts, so it never starts too loud
        bool haveWorkers; { std::lock_guard<std::mutex> lk(wm_); haveWorkers = !workers_.empty(); }
        bool testing = testCh_ >= 0 && GetTickCount64() < testUntil_;
        if (haveWorkers || testing || demoLive_.load()) lastWanted = now;
        DemoTick(now);
        EnsureRender(now - lastWanted < 3000);
        // The meters need a capture stream on the speakers and constant FFTs: only while someone looks.
        if (viewers_ > 0) lastViewed = now;
        EnsureMonitor(lastViewed && now - lastViewed < 3000);
        Sleep(100);
    }
    // shutdown
    DemoEnd(0);
    std::vector<std::shared_ptr<Worker>> ws; { std::lock_guard<std::mutex> lk(wm_); ws = workers_; }
    for (auto& w : ws) StopWorker(w);
    renderRun_ = false; if (render_.joinable()) render_.join();
    { std::lock_guard<std::mutex> lk(dm_); demoLive_ = nullptr; demoPlayer_.reset(); }
    monitorRun_ = false; if (monitor_.joinable()) monitor_.join();
    vol_.Reset(); volDevId_.clear(); volEnum.Reset();
    Log("engine: stopped");
    CoUninitialize();
}

// ------------------------------------------------------------------------------------------------
// Render thread: one shared-mode 5.1 stream on the target output
// ------------------------------------------------------------------------------------------------
void Engine::RenderMain() {
    bool force71; { std::lock_guard<std::mutex> lk(sm_); force71 = s_.force71; }   // --out71, testing only
    ThreadAudioSetup ts(true);
    ComPtr<IMMDeviceEnumerator> en; ComPtr<IMMDevice> dev; ComPtr<IAudioClient> ac;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    if (SUCCEEDED(hr)) hr = en->GetDevice(renderDevId_.c_str(), &dev);
    if (SUCCEEDED(hr)) hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &ac);
    // Match the speaker setup: 5.1 with back or side surrounds as configured, 7.1 natively.
    int outCh = 6; DWORD mask = 0x3F;
    { WAVEFORMATEX* mf = nullptr;
      if (SUCCEEDED(hr) && SUCCEEDED(ac->GetMixFormat(&mf)) && mf) {
          DWORD m = mf->wFormatTag == WAVE_FORMAT_EXTENSIBLE ? ((WAVEFORMATEXTENSIBLE*)mf)->dwChannelMask : 0;
          if (mf->nChannels == 6 && m == 0x60F) mask = m;
          else if (mf->nChannels == 8 && m == 0x63F) { outCh = 8; mask = 0x63F; }
          CoTaskMemFree(mf);
      } }
    if (force71) { outCh = 8; mask = 0x63F; }
    outCh_ = outCh;
    auto fmt = FloatFmt(outCh, kRate, mask);
    if (SUCCEEDED(hr)) hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 200000, 0, (WAVEFORMATEX*)&fmt, nullptr);
    if (FAILED(hr)) { Log("render: init failed %08x", (unsigned)hr); if (demoLive_.load()) { demoWhy_ = 2; demoLive_ = nullptr; } renderFailed_ = true; Sleep(1000); return; }
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ac->SetEventHandle(ev);
    UINT32 bufFrames = 0; ac->GetBufferSize(&bufFrames);
    REFERENCE_TIME defP = 100000, minP = 0; ac->GetDevicePeriod(&defP, &minP);
    UINT32 period = (UINT32)(defP * kRate / 10000000);
    UINT32 targetPad = std::min<UINT32>(bufFrames, period + period / 4);
    ComPtr<IAudioRenderClient> rc; ac->GetService(IID_PPV_ARGS(&rc));
    ComPtr<IAudioClock> clock; UINT64 clockHz = 0; if (SUCCEEDED(ac->GetService(IID_PPV_ARGS(&clock)))) clock->GetFrequency(&clockHz);
    { ComPtr<IAudioSessionControl> sc; if (SUCCEEDED(ac->GetService(IID_PPV_ARGS(&sc)))) sc->SetDisplayName(L"BetterAudioForWindows (upmix)", nullptr); }

    Upmixer fill, full;
    fill.init(kRate, 512, true);
    full.init(kRate, 1024, false);
    float prm[P_COUNT]; int localVer = -1, localRoomVer = -1;
    float roomGain[6] = {1, 1, 1, 1, 1, 1};   // Full-mode level compensation, also used for the test sound
    std::vector<float> inFill(2 * kMaxBlock), inFull(2 * kMaxBlock), pass(6 * kMaxBlock), tmp(6 * kMaxBlock), outA(6 * kMaxBlock), outB(6 * kMaxBlock), mix(6 * kMaxBlock);
    std::vector<std::shared_ptr<Worker>> snap; snap.reserve(64);
    SurroundExpander expand; expand.init(kRate);
    int quietFill = kRate, quietFull = kRate;   // samples of silent input: an idle upmixer is skipped
    PinkNoise pink; double testPhase = 0;
    std::vector<float> demoBuf(6 * kMaxBlock); demo::Player* demoSeen = nullptr; float duck = 1.f;
    uint64_t written = targetPad, demoAt = 0;   // frames handed to the device; the one where the demo began
    double oursAcc[6] = {}; size_t oursN = 0;
    double fillSum = 0; int fillCnt = 0;
    LARGE_INTEGER qf; QueryPerformanceFrequency(&qf);
    float load = 0, vol = sinkGain_;
    uint64_t renderFrames = 0, diagFrames = 0; LARGE_INTEGER diagT0; QueryPerformanceCounter(&diagT0);

    { BYTE* p; if (SUCCEEDED(rc->GetBuffer(targetPad, &p))) rc->ReleaseBuffer(targetPad, AUDCLNT_BUFFERFLAGS_SILENT); }
    ac->Start();
    Log("render: started (%u frame buffer, %u frame period, %d ch, mask %03lx)", bufFrames, period, outCh, mask);

    while (renderRun_) {
        WaitForSingleObject(ev, 200);
        UINT32 pad = 0;
        hr = ac->GetCurrentPadding(&pad);
        if (FAILED(hr)) { Log("render: device lost %08x", (unsigned)hr); renderFailed_ = true; break; }
        // The queue starts small for low delay. If the device ever finds it empty (it pulls in
        // larger or uneven chunks than one period, e.g. through its resampler), grow it a step.
        if (pad == 0) {
            xruns_++;
            if (targetPad < bufFrames) { targetPad = std::min<UINT32>(bufFrames, targetPad + period / 4); Log("render: output ran dry, queue now %u frames", targetPad); }
        }
        if (pad >= targetPad) continue;
        UINT32 n = std::min<UINT32>(targetPad - pad, kMaxBlock);
        LARGE_INTEGER t0; QueryPerformanceCounter(&t0);

        if (paramVer_.load() != localVer) {
            std::unique_lock<std::mutex> lk(sm_, std::try_to_lock);
            if (lk.owns_lock()) { memcpy(prm, s_.params, sizeof(prm)); localVer = paramVer_.load(); lk.unlock(); fill.setParams(prm); full.setParams(prm); }
        }
        if (roomVer_.load() != localRoomVer) {
            std::unique_lock<std::mutex> lk(sm_, std::try_to_lock);
            if (lk.owns_lock()) {
                RoomLayout rl = s_.room; localRoomVer = roomVer_.load(); lk.unlock();
                RoomComp cFill = ComputeRoom(rl, true), cFull = ComputeRoom(rl, false);
                fill.setRoom(cFill); full.setRoom(cFull);
                for (int c = 0; c < 6; c++) roomGain[c] = DbToLin(cFull.gainDb[c]);
            }
        }
        bool byp = bypass_.load();
        fill.setBypass(byp); full.setBypass(byp);

        { std::unique_lock<std::mutex> lk(wm_, std::try_to_lock); if (lk.owns_lock()) snap.assign(workers_.begin(), workers_.end()); }
        std::fill(inFill.begin(), inFill.begin() + 2 * n, 0.f);
        std::fill(inFull.begin(), inFull.begin() + 2 * n, 0.f);
        std::fill(pass.begin(), pass.begin() + 6 * n, 0.f);
        bool fedFill = false, fedFull = false;

        for (auto& w : snap) {
            int a = w->action.load(), r = w->route.load();
            int want = a == ACT_UPMIX ? (r == 1 ? DEST_FULL : DEST_FILL) : (a == ACT_PASS ? DEST_PASS : DEST_NONE);
            // 15 ms of slack: capture arrives in 10 ms packets whose phase against our render
            // period is arbitrary, so less than one packet plus margin underruns (measured).
            const size_t jitter = 720;
            size_t av = w->ring.avail();
            if (!w->primed) { if (av >= jitter + n) { w->primed = true; w->drift.reset(); } else continue; }
            if (av > jitter + n + 2400) { w->ring.skip(av - (jitter + n)); w->skipFrames += av - (jitter + n); drops_++; }
            // Resample by a hair so the app's clock and the speakers' clock stay in step.
            const double ratio = w->drift.ratio();
            size_t need = (size_t)w->rs.needed((int)n, ratio), got = w->ring.read(w->rs.tail(), need);
            w->outFrames += got;
            if (got < need) { std::fill(w->rs.tail() + 6 * got, w->rs.tail() + 6 * need, 0.f); xruns_++; w->primed = false; }
            w->rs.commit((int)need); w->rs.produce(tmp.data(), (int)n, ratio);
            size_t left = w->ring.avail();
            w->drift.update((int)left, (int)n);
            fillSum += (double)left; fillCnt++;
            float tgt = (w->dest == want && want != DEST_NONE) ? 1.f : 0.f;
            float g = w->gain;
            if (w->dest == DEST_PASS) {       // native 5.1 keeps its centre, subwoofer and rears
                for (UINT32 i = 0; i < n; i++) { g += (tgt - g) * 0.002f; for (int c = 0; c < 6; c++) pass[6 * i + c] += tmp[6 * i + c] * g; }
            } else {
                float* d = w->dest == DEST_FILL ? inFill.data() : w->dest == DEST_FULL ? inFull.data() : nullptr;
                (w->dest == DEST_FILL ? fedFill : fedFull) |= d != nullptr;
                for (UINT32 i = 0; i < n; i++) {
                    g += (tgt - g) * 0.002f;
                    if (d) { d[2 * i] += tmp[6 * i] * g; d[2 * i + 1] += tmp[6 * i + 1] * g; }
                }
            }
            w->gain = g;
            if (w->dest != want && g < 1e-3f) { w->dest = want; w->gain = 0; }
        }

        // keep running for a second after the last input so tails and smoothing finish, then rest
        quietFill = fedFill ? 0 : std::min(kRate, quietFill + (int)n);
        quietFull = fedFull ? 0 : std::min(kRate, quietFull + (int)n);
        if (quietFill < kRate) fill.process(inFill.data(), outA.data(), (int)n); else std::fill(outA.begin(), outA.begin() + 6 * n, 0.f);
        if (quietFull < kRate) full.process(inFull.data(), outB.data(), (int)n); else std::fill(outB.begin(), outB.begin() + 6 * n, 0.f);
        int tch = testCh_.load(); ULONGLONG nowT = GetTickCount64(); bool testOn = tch >= 0 && nowT < testUntil_.load();
        const float volTgt = sinkGain_;
        demo::Player* dp = demoLive_.load(std::memory_order_acquire);
        if (dp) {
            if (dp != demoSeen) { demoSeen = dp; demoAt = written; }
            dp->render(demoBuf.data(), (int)n);
        }
        for (UINT32 i = 0; i < n; i++) {
            // last step, after compressor and limiter, so the slider works the same with every preset;
            // Fill apps already play through the speakers' own volume
            vol += (volTgt - vol) * 0.001f;
            if (fabsf(volTgt - vol) < 1e-6f) vol = volTgt;
            for (int c = 0; c < 6; c++) mix[6 * i + c] = outA[6 * i + c] + (outB[6 * i + c] + pass[6 * i + c] * roomGain[c]) * vol;
            if (dp || duck < 1.f) {     // the demo: our other sound fades out for it (0.5 s) and comes back afterwards (1 s)
                duck = std::max(0.f, std::min(1.f, duck + (dp ? -2.f / kRate : 1.f / kRate)));
                const float d = duck * duck * (3.f - 2.f * duck);
                for (int c = 0; c < 6; c++) mix[6 * i + c] = mix[6 * i + c] * d + (dp ? demoBuf[6 * i + c] * vol : 0.f);
            }
            if (testOn) {
                double env = std::min(1.0, std::min(testPhase / 2400.0, (double)(testUntil_.load() - nowT) / 50.0));
                // about -20 dBFS (LFE a little hotter, it is band-limited by the sub), level-matched
                // for the speaker's distance so the test sounds equally loud at the seat, and at the
                // Windows volume where Full mode follows it, so it is never louder than the music
                float v = (tch == 3 ? 0.25f : 0.1f) * pink.next() * (float)env * roomGain[tch] * vol;
                mix[6 * i + tch] += v; testPhase += 1;
            }
            for (int c = 0; c < 6; c++) { float v = std::max(-1.f, std::min(1.f, mix[6 * i + c])); mix[6 * i + c] = v; oursAcc[c] += (double)v * v; }
        }
        if (!testOn) testPhase = 0;
        oursN += n;
        if (oursN >= 2400) {
            std::unique_lock<std::mutex> lk(mm_, std::try_to_lock);
            if (lk.owns_lock()) {
                for (int c = 0; c < 6; c++) { oursDb_[c] = ToDb((float)sqrt(oursAcc[c] / oursN)); oursAcc[c] = 0; }
                oursN = 0; lastOursUpdate_ = GetTickCount64();
            }
        }

        BYTE* p = nullptr;
        hr = rc->GetBuffer(n, &p);
        if (FAILED(hr)) { Log("render: GetBuffer failed %08x", (unsigned)hr); renderFailed_ = true; break; }
        if (outCh == 8) expand.process(mix.data(), (float*)p, (int)n);
        else memcpy(p, mix.data(), sizeof(float) * 6 * n);
        rc->ReleaseBuffer(n, 0);
        written += n;
        if (dp) {
            // When does demo time 0 leave the speakers? From the device's own play position, so the
            // visuals match what is heard and not what is still queued.
            UINT64 cp = 0, cq = 0; const bool haveClock = clockHz && clock->GetPosition(&cp, &cq) == S_OK && cp;
            const double heard = haveClock ? (double)cp * kRate / clockHz : (double)(written - n) - pad, at = haveClock ? cq * 1e-7 : ClockSeconds();
            demoT0_ = at + ((double)demoAt + dp->delay() - heard) / kRate;
            demoLatMs_ = (float)(((double)written - heard + dp->delay()) * 1000.0 / kRate);
            if (dp->finished()) { demoSeen = nullptr; demoLive_.store(nullptr, std::memory_order_release); }
        }

        LARGE_INTEGER t1; QueryPerformanceCounter(&t1);
        double used = (double)(t1.QuadPart - t0.QuadPart) / qf.QuadPart, avail = (double)n / kRate;
        load = load * 0.95f + 0.05f * (float)(100.0 * used / avail);
        cpu_ = load;
        if (fillCnt > 50) {
            double ringMs = fillSum / fillCnt * 1000.0 / kRate, padMs = (double)targetPad * 1000.0 / kRate;
            latFill_ = (float)(10.0 + ringMs + (512 + fill.lookahead()) * 1000.0 / kRate + padMs);
            latFull_ = (float)(10.0 + ringMs + full.latency() * 1000.0 / kRate + padMs);
            fillSum = 0; fillCnt = 0;
        }
        limDb_ = ToDb(std::min(fill.limiterGain(), full.limiterGain()));

        // diagnostics once a minute (after 10 s the first time): device consumption vs. what each capture delivers
        renderFrames += n;
        LARGE_INTEGER tn; QueryPerformanceCounter(&tn);
        double el = (double)(tn.QuadPart - diagT0.QuadPart) / qf.QuadPart;
        if (el >= (diagFrames ? 60.0 : 10.0)) {
            Log("render: %.0f frames/s, padding %u, underruns %d, resyncs %d", (renderFrames - diagFrames) / el, pad, xruns_.load(), drops_.load());
            for (auto& w : snap) {
                uint64_t in = w->inFrames.load();
                Log("  pid %lu %s: in %.0f/s, out %.0f/s, skipped %llu, buffered %zu, clock %+.0f ppm", w->pid, w->key.c_str(), (in - w->lastIn) / el, (w->outFrames - w->lastOut) / el,
                    (unsigned long long)w->skipFrames, w->ring.avail(), (w->drift.ratio() - 1) * 1e6);
                w->lastIn = in; w->lastOut = w->outFrames;
            }
            diagT0 = tn; diagFrames = renderFrames;
        }
    }
    ac->Stop();
    CloseHandle(ev);
    { std::lock_guard<std::mutex> lk(mm_); for (int c = 0; c < 6; c++) oursDb_[c] = -120.f; }
    Log("render: stopped");
}

// ------------------------------------------------------------------------------------------------
// Monitor thread: loopback of the whole 5.1 output for the dashboard (levels + spectrum)
// ------------------------------------------------------------------------------------------------
void Engine::MonitorMain() {
    ThreadAudioSetup ts(false);
    ComPtr<IMMDeviceEnumerator> en; ComPtr<IMMDevice> dev; ComPtr<IAudioClient> ac;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    if (SUCCEEDED(hr)) hr = en->GetDevice(monitorDevId_.c_str(), &dev);
    if (SUCCEEDED(hr)) hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &ac);
    WAVEFORMATEX* mf = nullptr;
    if (SUCCEEDED(hr)) hr = ac->GetMixFormat(&mf);
    if (SUCCEEDED(hr)) hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 1000000, 0, mf, nullptr);
    ComPtr<IAudioCaptureClient> cc;
    if (SUCCEEDED(hr)) hr = ac->GetService(IID_PPV_ARGS(&cc));
    if (SUCCEEDED(hr)) hr = ac->Start();
    if (FAILED(hr)) { Log("monitor: init failed %08x", (unsigned)hr); if (mf) CoTaskMemFree(mf); monitorFailed_ = true; Sleep(2000); return; }

    const int C = mf->nChannels, SR = (int)mf->nSamplesPerSec, bits = mf->wBitsPerSample;
    bool isFloat = mf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                   (mf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && ((WAVEFORMATEXTENSIBLE*)mf)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
    CoTaskMemFree(mf);
    { std::lock_guard<std::mutex> lk(mm_); monChannels_ = C; monRate_ = SR; }
    Log("monitor: %d ch, %d Hz, %d-bit %s", C, SR, bits, isFloat ? "float" : "int");

    int Nfft = 1024; while (Nfft < SR / 24) Nfft *= 2;
    FFT fft; fft.init(Nfft);
    std::vector<float> hann(Nfft); double wsum = 0;
    for (int i = 0; i < Nfft; i++) { hann[i] = (float)(0.5 - 0.5 * cos(2 * kPi * i / Nfft)); wsum += hann[i]; }
    std::vector<float> ring[6]; for (auto& r : ring) r.assign(Nfft, 0.f);
    int rpos = 0;
    std::vector<cpx> z(Nfft);
    int bk0[kBands], bk1[kBands];
    for (int b = 0; b < kBands; b++) {
        double f0 = 25.0 * pow(20000.0 / 25.0, (double)b / kBands), f1 = 25.0 * pow(20000.0 / 25.0, (double)(b + 1) / kBands);
        bk0[b] = std::max(1, (int)floor(f0 * Nfft / SR)); bk1[b] = std::max(bk0[b], (int)ceil(f1 * Nfft / SR) - 1);
        bk1[b] = std::min(bk1[b], Nfft / 2 - 1); bk0[b] = std::min(bk0[b], bk1[b]);
    }
    double sum[6] = {}; float pk[6] = {}; size_t cnt = 0;
    ULONGLONG lastPub = GetTickCount64(), lastData = GetTickCount64();
    std::vector<float> spec(6 * kBands);

    while (monitorRun_) {
        Sleep(10);
        UINT32 packet = 0;
        while (SUCCEEDED(hr = cc->GetNextPacketSize(&packet)) && packet) {
            BYTE* p; UINT32 n; DWORD fl;
            if (FAILED(cc->GetBuffer(&p, &n, &fl, nullptr, nullptr))) break;
            bool silent = (fl & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
            for (UINT32 i = 0; i < n; i++) {
                for (int c = 0; c < 6; c++) {
                    auto at = [&](int ch) {
                        size_t idx = (size_t)i * C + ch;
                        if (isFloat) return ((const float*)p)[idx];
                        if (bits == 16) return ((const int16_t*)p)[idx] / 32768.f;
                        if (bits == 32) return ((const int32_t*)p)[idx] / 2147483648.f;
                        return 0.f;
                    };
                    float v = silent || c >= C ? 0.f : at(c);
                    if (C == 8 && c >= 4 && !silent) v = 0.70710678f * (v + at(c + 2));   // 7.1: back + side as one rear level
                    sum[c] += (double)v * v; pk[c] = std::max(pk[c], fabsf(v));
                    ring[c][rpos] = v;
                }
                if (++rpos >= Nfft) rpos = 0;
            }
            cnt += n; lastData = GetTickCount64();
            cc->ReleaseBuffer(n);
        }
        if (FAILED(hr)) { Log("monitor: device lost %08x", (unsigned)hr); monitorFailed_ = true; break; }
        ULONGLONG now = GetTickCount64();
        if (now - lastPub < 50) continue;
        lastPub = now;
        float rms[6], pkd[6];
        bool stale = now - lastData > 150; // loopback delivers no packets while the output is idle
        for (int c = 0; c < 6; c++) { rms[c] = (cnt && !stale) ? ToDb((float)sqrt(sum[c] / cnt)) : -120.f; pkd[c] = stale ? -120.f : ToDb(pk[c]); sum[c] = 0; pk[c] = 0; }
        cnt = 0;
        if (stale) for (auto& r : ring) std::fill(r.begin(), r.end(), 0.f);
        for (int pr = 0; pr < 3; pr++) {
            int a = 2 * pr, b = 2 * pr + 1;
            for (int i = 0; i < Nfft; i++) { int k = (rpos + i) % Nfft; z[i] = cpx(ring[a][k] * hann[i], ring[b][k] * hann[i]); }
            fft.run(z.data(), false);
            for (int band = 0; band < kBands; band++) {
                float ma = 0, mb = 0;
                for (int k = bk0[band]; k <= bk1[band]; k++) {
                    cpx zk = z[k], zn = std::conj(z[Nfft - k]);
                    cpx A = (zk + zn) * 0.5f; cpx B = (zk - zn) * cpx(0, -0.5f);
                    ma = std::max(ma, std::norm(A)); mb = std::max(mb, std::norm(B));
                }
                spec[a * kBands + band] = ToDb((float)(2.0 * sqrt(ma) / wsum));
                spec[b * kBands + band] = ToDb((float)(2.0 * sqrt(mb) / wsum));
            }
        }
        std::lock_guard<std::mutex> lk(mm_);
        for (int c = 0; c < 6; c++) { rmsDb_[c] = rms[c]; pkDb_[c] = pkd[c]; }
        spec_ = spec;
    }
    ac->Stop();
    std::lock_guard<std::mutex> lk(mm_);
    for (int c = 0; c < 6; c++) { rmsDb_[c] = pkDb_[c] = -120.f; }
    std::fill(spec_.begin(), spec_.end(), -120.f);
}

// ------------------------------------------------------------------------------------------------
// JSON snapshots
// ------------------------------------------------------------------------------------------------
std::string Engine::MetaJson() {
    std::string j = "{\"params\":[";
    for (int i = 0; i < P_COUNT; i++) {
        const auto& p = kParams[i];
        if (i) j += ",";
        j += "{\"id\":" + JStr(p.id) + ",\"label\":" + JStr(p.label) + ",\"unit\":" + JStr(p.unit) + ",\"group\":" + JStr(p.group) +
             ",\"min\":" + JNum(p.min) + ",\"max\":" + JNum(p.max) + ",\"step\":" + JNum(p.step) + ",\"def\":" + JNum(p.def) + ",\"help\":" + JStr(p.help) + "}";
    }
    j += "],\"presets\":[";
    for (int i = 0; i < kPresetCount; i++) {
        const auto& p = kPresets[i];
        if (i) j += ",";
        j += "{\"id\":" + JStr(p.id) + ",\"name\":" + JStr(p.name) + ",\"basis\":" + JStr(p.basis) + ",\"desc\":" + JStr(p.desc) + ",\"v\":[";
        for (int k = 0; k < P_COUNT; k++) { if (k) j += ","; j += JNum(p.v[k]); }
        j += "]}";
    }
    j += "],\"bands\":[";
    for (int b = 0; b < kBands; b++) { if (b) j += ","; j += JNum(25.0 * pow(20000.0 / 25.0, (b + 0.5) / kBands), 0); }
    j += "]}";
    return j;
}

static std::string DevJson(const DevInfo& d) {
    return "{\"id\":" + JStrW(d.id) + ",\"name\":" + JStrW(d.name) + ",\"ch\":" + std::to_string(d.channels) + ",\"rate\":" + std::to_string(d.rate) + ",\"def\":" + (d.isDefault ? "true" : "false") + "}";
}

std::string Engine::StateJson() {
    static const char* kContent[] = {"unknown", "stereo", "multi", "silent"};
    std::lock_guard<std::mutex> lk(sm_);
    std::string j = "{\"mode\":" + std::to_string(s_.mode) + ",\"preset\":" + JStr(s_.preset);
    const float* pv = PresetValues(s_, s_.preset);
    j += ",\"userPresets\":[";
    for (size_t i = 0; i < s_.userPresets.size(); i++) {
        auto& u = s_.userPresets[i];
        j += (i ? ",{\"id\":" : "{\"id\":") + JStr(u.id) + ",\"name\":" + JStr(u.name) + ",\"v\":[";
        for (int k = 0; k < P_COUNT; k++) { if (k) j += ","; j += JNum(u.v[k]); }
        j += "]}";
    }
    j += "]";
    j += ",\"edited\":" + std::string(pv && memcmp(pv, s_.params, sizeof(s_.params)) != 0 ? "true" : "false");
    j += ",\"bypass\":" + std::string(bypass_ ? "true" : "false");
    j += ",\"params\":[";
    for (int i = 0; i < P_COUNT; i++) { if (i) j += ","; j += JNum(s_.params[i]); }
    {
        const RoomLayout& r = s_.room;
        RoomComp cu = ComputeRoom(r, false), cf = ComputeRoom(r, true);
        auto arr = [](const float* v, int prec) { std::string a = "["; for (int i = 0; i < 6; i++) { if (i) a += ","; a += JNum(v[i], prec); } return a + "]"; };
        j += "],\"room\":{\"w\":" + JNum(r.w) + ",\"d\":" + JNum(r.d) + ",\"lx\":" + JNum(r.lx) + ",\"ly\":" + JNum(r.ly) +
             ",\"comp\":" + (r.comp ? "true" : "false") + ",\"spk\":[";
        for (int i = 0; i < 6; i++) { if (i) j += ","; j += "[" + JNum(r.sx[i]) + "," + JNum(r.sy[i]) + "]"; }
        j += "],\"dist\":" + arr(cu.dist, 2) + ",\"angle\":" + arr(cu.angle, 0) + ",\"delay\":" + arr(cu.delayMs, 2) +
             ",\"gain\":" + arr(cu.gainDb, 1) + ",\"fillGain\":" + arr(cf.gainDb, 1) + "}";
    }
    j += ",\"target\":" + (haveTarget_ ? DevJson(target_) : std::string("null"));
    j += ",\"sink\":" + (haveSink_ ? DevJson(sink_) : std::string("null"));
    j += ",\"targetAuto\":" + std::string(s_.targetId.empty() ? "true" : "false") + ",\"sinkAuto\":" + std::string(s_.sinkId.empty() ? "true" : "false");
    j += ",\"devices\":[";
    for (size_t i = 0; i < devices_.size(); i++) { if (i) j += ","; j += DevJson(devices_[i]); }
    j += "],\"apps\":[";
    std::vector<std::shared_ptr<AppView>> list;
    for (auto& a : apps_) list.push_back(a.second);
    std::sort(list.begin(), list.end(), [](const std::shared_ptr<AppView>& a, const std::shared_ptr<AppView>& b) {
        if (a->active != b->active) return a->active;
        return a->name < b->name;
    });
    bool first = true;
    for (auto& a : list) {
        if (!first) j += ","; first = false;
        auto rit = s_.rules.find(a->key);
        int rule = rit == s_.rules.end() ? RULE_DEFAULT : rit->second;
        j += "{\"key\":" + JStr(a->key) + ",\"name\":" + JStr(a->name) + ",\"active\":" + (a->active ? "true" : "false") +
             ",\"route\":" + JStr(a->onSink ? "full" : (a->onTarget ? "fill" : "")) + ",\"content\":" + JStr(kContent[a->content]) +
             ",\"status\":" + JStr(a->status) + ",\"upmixing\":" + (a->upmixing ? "true" : "false") + ",\"rule\":" + std::to_string(rule) +
             ",\"media\":" + (a->media ? "true" : "false") + ",\"eligible\":" + (EligibleFor(a->key, s_.mode, s_.rules) ? "true" : "false") +
             ",\"level\":" + JNum(a->level, 1) + ",\"pids\":" + std::to_string(a->pids.size()) + "}";
    }
    j += "],\"engine\":{\"render\":" + std::string(renderRun_.load() ? "true" : "false") + ",\"monitor\":" + (monitorRun_.load() ? "true" : "false") +
         ",\"latFill\":" + JNum(latFill_.load(), 0) + ",\"latFull\":" + JNum(latFull_.load(), 0) + ",\"cpu\":" + JNum(cpu_.load(), 1) +
         ",\"outCh\":" + std::to_string(renderRun_ ? outCh_.load() : 0) + ",\"vol\":" + JNum(winVol_) + ",\"mute\":" + (winMute_ ? "true" : "false") + ",\"volFollow\":" + (volFollow_ ? "true" : "false") + ",\"xruns\":" + std::to_string(xruns_.load()) + ",\"drops\":" + std::to_string(drops_.load()) + "}";
    j += ",\"warnings\":[";
    std::vector<std::string> warn;
    if (!haveTarget_) warn.push_back("No 5.1 (6-channel) output was found. Set your speakers to 5.1 in Windows Sound settings, or pick an output below.");
    else if (target_.channels > 0 && target_.channels < 6) warn.push_back("The selected output reports fewer than 6 channels; rear and centre speakers will be folded down by Windows.");
    if (haveTarget_ && !target_.isDefault) {
        std::string defName; for (auto& d : devices_) if (d.isDefault) defName = W2U(d.name);
        if (!defName.empty()) warn.push_back("Your default output is \"" + defName + "\". Apps playing there are not upmixed.");
    }
    for (size_t i = 0; i < warn.size(); i++) { if (i) j += ","; j += JStr(warn[i]); }
    j += "]}";
    return j;
}

std::string Engine::MetersJson() {
    std::lock_guard<std::mutex> lk(mm_);
    std::string j = "{\"rms\":[";
    for (int c = 0; c < 6; c++) { if (c) j += ","; j += JNum(rmsDb_[c], 1); }
    j += "],\"pk\":[";
    for (int c = 0; c < 6; c++) { if (c) j += ","; j += JNum(pkDb_[c], 1); }
    bool oursFresh = GetTickCount64() - lastOursUpdate_.load() < 500;
    j += "],\"ours\":[";
    for (int c = 0; c < 6; c++) { if (c) j += ","; j += JNum(oursFresh ? oursDb_[c] : -120.f, 1); }
    j += "],\"sp\":[";
    for (size_t i = 0; i < spec_.size(); i++) { if (i) j += ","; j += std::to_string((int)lrintf(std::max(-120.f, spec_[i]))); }
    // demo: st 0 = idle, 1 = starting, 2 = playing, 3 = fading out; t = what is heard now
    const int run = demoRun_; const bool live = demoLive_.load() != nullptr; const double t0 = demoT0_;
    j += "],\"demo\":{\"run\":" + std::to_string(run) + ",\"st\":" + std::to_string(!live ? 0 : demoStopping_ ? 3 : t0 > 0 ? 2 : 1) + ",\"why\":" + std::to_string(demoWhy_.load());
    if (live) j += std::string(",\"free\":") + (demoFree_ ? "true" : "false") + ",\"t\":" + JNum(t0 > 0 ? ClockSeconds() - t0 : -1.0, 4) + ",\"len\":" + JNum(demoLenS_.load(), 2) + ",\"lat\":" + JNum(demoLatMs_.load(), 1) + ",\"vol\":" + JNum(ToDb(sinkGain_), 1);
    j += "},\"ch\":" + std::to_string(monChannels_) + ",\"rate\":" + std::to_string(monRate_) +
         ",\"cpu\":" + JNum(cpu_.load(), 1) + ",\"lim\":" + JNum(limDb_.load(), 1) + ",\"latFill\":" + JNum(latFill_.load(), 0) + ",\"latFull\":" + JNum(latFull_.load(), 0) + "}";
    return j;
}
