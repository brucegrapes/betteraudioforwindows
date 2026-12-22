#pragma once
#include "util.h"
#include "dsp.h"
#include <atomic>
#include <thread>
#include <memory>
#include <map>
#include <functional>

// Modes
enum { MODE_OFF = 0, MODE_AUTO = 1, MODE_ALWAYS = 2 };
// Per-app rules
enum { RULE_DEFAULT = 0, RULE_ON = 1, RULE_OFF = 2 };

struct Settings {
    int mode = MODE_AUTO;
    std::string preset = "cinema";
    float params[dsp::P_COUNT];
    std::map<std::string, int> rules;       // identity exe (lower-case) -> rule
    std::wstring targetId, sinkId;          // empty = automatic
    std::wstring targetMatch, sinkMatch;    // command-line name overrides (testing)
    bool hotkey = true;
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
    void ApplyPreset(const std::string& id);
    void SetParam(int id, float v);
    void SetRule(const std::string& key, int rule);
    void SetBypass(bool b);
    void SpeakerTest(int ch);
    void SetTarget(const std::wstring& id);
    void SetSink(const std::wstring& id);
    void SetRoom(const dsp::RoomLayout& r);
    void ResetRoom();
    Settings GetSettings();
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
    void StopWorker(const std::shared_ptr<Worker>& w);
    void EnsureRender(bool want);
    void EnsureMonitor(bool want);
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

    // apps (for UI)
    std::map<std::string, std::shared_ptr<AppView>> apps_;

    // render
    std::thread render_;
    std::atomic<bool> renderRun_{false}, renderFailed_{false};
    std::wstring renderDevId_;
    std::atomic<int> paramVer_{1}, roomVer_{1};
    std::atomic<bool> bypass_{false};
    std::atomic<int> testCh_{-1};
    std::atomic<ULONGLONG> testUntil_{0};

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
