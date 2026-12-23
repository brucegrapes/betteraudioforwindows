#pragma once
#include "util.h"
#include "dsp.h"
#include "demo.h"
#include <atomic>
#include <thread>
#include <memory>
#include <map>
#include <functional>
#include <wrl/client.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>

// Modes
enum { MODE_OFF = 0, MODE_AUTO = 1, MODE_ALWAYS = 2 };
// Per-app rules
enum { RULE_DEFAULT = 0, RULE_ON = 1, RULE_OFF = 2 };

// A preset the user saved from the Sound page.
struct UserPreset { std::string id, name; float v[dsp::P_COUNT]; };
constexpr size_t kMaxUserPresets = 24;

struct Settings {
    int mode = MODE_AUTO;
    std::string preset = "cinema";
    float params[dsp::P_COUNT];
    std::map<std::string, int> rules;       // identity exe (lower-case) -> rule
    std::wstring targetId, sinkId;          // empty = automatic
    std::wstring targetMatch, sinkMatch;    // command-line name overrides (testing)
    bool force71 = false;                   // command line --out71 (testing the 7.1 path)
    bool sinkTest = false;                  // --dev: sink may equal target and is always followed
    bool hotkey = true;
    std::vector<UserPreset> userPresets;
    dsp::RoomLayout room;                   // speaker + seat positions for distance compensation
    Settings() { dsp::DefaultParams(params); }
};

struct Worker;
struct AppView;
struct DevInfo { std::wstring id, name; int channels = 0, rate = 0; bool isDefault = false; };

class Engine {
public:
    Engine();
    ~Engine();
    bool Start(const Settings& s);
    void Stop();

    // Commands (any thread)
    void SetMode(int m);
    int  Mode();
    bool ApplyPreset(const std::string& id);
    bool SavePreset(const std::string& name);       // current values -> own preset (same name = overwrite)
    bool DeletePreset(const std::string& id);
    void SetParam(int id, float v);
    bool SetRule(const std::string& key, int rule);
    void SetBypass(bool b);
    void SpeakerTest(int ch);
    void SetDemoDir(const std::wstring& dir) { demoDir_ = dir; }
    std::string DemoStart(bool free);               // surround demo, or its "Your turn" part; empty = started, otherwise what went wrong
    void DemoStop();                                // short fade
    void DemoMove(float x, float y, int sel);       // "Your turn": where the sound is (seat = 0,0, ahead = 0,1) and which one
    std::string DemoJson();                         // the checked score for the visuals, or {"error":...}
    void SetVolume(float v);                        // the Windows volume that is audible now (user action only)
    void SetMute(bool m);
    void SetTarget(const std::wstring& id);
    void SetSink(const std::wstring& id);
    void SetRoom(const dsp::RoomLayout& r);
    void ResetRoom();
    Settings GetSettings();
    void SetViewers(int n);                         // connected dashboards; the meters run only for them
    int  Viewers() const { return viewers_; }
    int  UpmixingCount();
    std::string PresetName();

    // Snapshots for the dashboard
    std::string MetaJson();     // static: parameter + preset tables
    std::string StateJson();    // slow-changing state (about 1 Hz)
    std::string MetersJson();   // live meters + spectrum (about 20 Hz)
    std::atomic<int> stateVersion{0};

    std::function<void()> onSettingsChanged;

private:
    void ControlMain();
    void RenderMain();
    void MonitorMain();
    void Scan(bool devicesToo);
    void FollowSinkVolume(IMMDeviceEnumerator* en);
    void StopWorker(const std::shared_ptr<Worker>& w);
    void EnsureRender(bool want);
    void EnsureMonitor(bool want);
    std::shared_ptr<const demo::Show> DemoShow(bool reload, std::string& err);
    void DemoTick(ULONGLONG now);
    void DemoEnd(int why);
    bool Eligible(const std::string& key);
    void Changed(bool persist);

    Settings s_;
    std::mutex sm_;                       // guards s_, apps_, devices_, target/sink
    std::atomic<bool> stop_{false}, kick_{false};
    std::thread control_;

    // devices
    std::vector<DevInfo> devices_;
    DevInfo target_, sink_;
    bool haveTarget_ = false, haveSink_ = false;

    // workers
    std::mutex wm_;
    std::vector<std::shared_ptr<Worker>> workers_;
    std::map<DWORD, ULONGLONG> failedPids_;
    bool retiring_ = false;               // control thread: a worker is fading out

    // apps (for UI)
    std::map<std::string, std::shared_ptr<AppView>> apps_;

    // render
    std::thread render_;
    std::atomic<bool> renderRun_{false}, renderFailed_{false};
    std::wstring renderDevId_;
    std::atomic<int> paramVer_{1}, roomVer_{1};
    std::atomic<bool> bypass_{false};
    std::atomic<int> viewers_{0}, outCh_{0};
    // Windows volume of the silent output, applied to Full mode while that output is the default
    std::atomic<float> sinkGain_{1.f}, winVol_{-1.f};       // linear gain; Windows slider 0..1, -1 = unknown
    std::atomic<bool> winMute_{false}, volFollow_{false};
    std::atomic<float> volReq_{-1.f}; std::atomic<int> muteReq_{-1};           // from the dashboard
    std::wstring volDevId_; Microsoft::WRL::ComPtr<IAudioEndpointVolume> vol_;   // control thread only
    std::atomic<int> testCh_{-1};
    std::atomic<ULONGLONG> testUntil_{0};

    // surround demo: loaded on a dashboard thread, played by the render thread through demoLive_
    std::wstring demoDir_;
    std::mutex demoLoadM_; std::shared_ptr<const demo::Show> demoShow_; ULONGLONG demoUsed_ = 0;
    std::mutex dm_; std::unique_ptr<demo::Player> demoPlayer_;                                 // freed only after demoLive_ is null
    std::atomic<demo::Player*> demoLive_{nullptr};      // the render thread clears it after its last use
    std::atomic<bool> demoFree_{false}, demoStopping_{false};
    std::atomic<ULONGLONG> demoStarted_{0}, demoMoved_{0};
    std::atomic<int> demoRun_{0}, demoWhy_{0};          // runs so far; why the last one ended early (1 = output changed, 2 = could not open it)
    std::atomic<double> demoT0_{0};                     // clock time (s) at which demo time 0 leaves the speakers, 0 = not playing yet
    std::atomic<float> demoLenS_{0}, demoLatMs_{0};

    // monitor
    std::thread monitor_;
    std::atomic<bool> monitorRun_{false}, monitorFailed_{false};
    std::wstring monitorDevId_;

    // live stats
    std::mutex mm_;
    float rmsDb_[6], pkDb_[6], oursDb_[6];
    std::vector<float> spec_;   // 6 x kBands
    int monChannels_ = 0, monRate_ = 0;
    std::atomic<float> cpu_{0}, latFill_{0}, latFull_{0}, limDb_{0};
    std::atomic<int> xruns_{0}, drops_{0};
    std::atomic<ULONGLONG> lastOursUpdate_{0};
};
