// Feasibility spike for BetterAudioForWindows.
//   spike tone <deviceNameSubstr> <seconds>          play L=440Hz / R=660Hz on a device
//   spike sessions <deviceNameSubstr>                 list audio sessions + per-channel meters (read-only)
//   spike capture <pid> <channels> <seconds> [muteDevSubstr]
//        process-loopback capture of pid tree; if muteDevSubstr is given, the pid's session on that
//        device is muted at t=3s, unmuted at t=6s, volume 0 at t=8s, restored at t=11s.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <audioclientactivationparams.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <cstdio>
#include <cmath>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

static std::wstring DevName(IMMDevice* d) {
    ComPtr<IPropertyStore> ps; PROPVARIANT pv; PropVariantInit(&pv);
    std::wstring n;
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) n = pv.pwszVal;
    PropVariantClear(&pv);
    return n;
}

static ComPtr<IMMDevice> FindDevice(const wchar_t* substr) {
    ComPtr<IMMDeviceEnumerator> en; CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    ComPtr<IMMDeviceCollection> col; en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col);
    UINT n = 0; col->GetCount(&n);
    for (UINT i = 0; i < n; i++) { ComPtr<IMMDevice> d; col->Item(i, &d); if (DevName(d.Get()).find(substr) != std::wstring::npos) return d; }
    return nullptr;
}

static std::wstring ProcName(DWORD pid) {
    std::wstring r = L"?";
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h) { wchar_t buf[MAX_PATH]; DWORD sz = MAX_PATH; if (QueryFullProcessImageNameW(h, 0, buf, &sz)) { r = buf; auto p = r.find_last_of(L'\\'); if (p != std::wstring::npos) r = r.substr(p + 1); } CloseHandle(h); }
    return r;
}

static WAVEFORMATEXTENSIBLE FloatFmt(int ch, int rate) {
    WAVEFORMATEXTENSIBLE f = {};
    f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE; f.Format.nChannels = (WORD)ch; f.Format.nSamplesPerSec = rate;
    f.Format.wBitsPerSample = 32; f.Format.nBlockAlign = (WORD)(4 * ch); f.Format.nAvgBytesPerSec = rate * 4 * ch;
    f.Format.cbSize = 22; f.Samples.wValidBitsPerSample = 32;
    f.dwChannelMask = ch == 6 ? 0x3F : ch == 2 ? 0x3 : 0x4;
    f.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return f;
}

static int Tone(const wchar_t* dev, int secs) {
    auto d = FindDevice(dev); if (!d) { wprintf(L"device not found\n"); return 1; }
    wprintf(L"tone on: %s  pid=%lu\n", DevName(d.Get()).c_str(), GetCurrentProcessId());
    ComPtr<IAudioClient> ac; d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &ac);
    auto f = FloatFmt(2, 48000);
    HRESULT hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 1000000, 0, (WAVEFORMATEX*)&f, nullptr);
    if (FAILED(hr)) { wprintf(L"init failed %08x\n", hr); return 1; }
    UINT32 bufFrames; ac->GetBufferSize(&bufFrames);
    ComPtr<IAudioRenderClient> rc; ac->GetService(IID_PPV_ARGS(&rc));
    ac->Start();
    double ph1 = 0, ph2 = 0; ULONGLONG end = GetTickCount64() + secs * 1000ULL;
    while (GetTickCount64() < end) {
        UINT32 pad; ac->GetCurrentPadding(&pad); UINT32 n = bufFrames - pad;
        if (n) { BYTE* p; if (SUCCEEDED(rc->GetBuffer(n, &p))) { float* s = (float*)p; for (UINT32 i = 0; i < n; i++) { s[2 * i] = 0.3f * (float)sin(ph1); s[2 * i + 1] = 0.3f * (float)sin(ph2); ph1 += 2 * 3.14159265 * 440 / 48000; ph2 += 2 * 3.14159265 * 660 / 48000; } rc->ReleaseBuffer(n, 0); } }
        Sleep(20);
    }
    ac->Stop();
    return 0;
}

static int Sessions(const wchar_t* dev) {
    auto d = FindDevice(dev); if (!d) { wprintf(L"device not found\n"); return 1; }
    wprintf(L"sessions on: %s\n", DevName(d.Get()).c_str());
    ComPtr<IAudioSessionManager2> sm; d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &sm);
    ComPtr<IAudioSessionEnumerator> se; sm->GetSessionEnumerator(&se);
    int n = 0; se->GetCount(&n);
    for (int i = 0; i < n; i++) {
        ComPtr<IAudioSessionControl> sc; se->GetSession(i, &sc);
        ComPtr<IAudioSessionControl2> sc2; sc.As(&sc2);
        DWORD pid = 0; sc2->GetProcessId(&pid);
        AudioSessionState st; sc->GetState(&st);
        ComPtr<IAudioMeterInformation> mi; sc.As(&mi);
        UINT mc = 0; float pk[8] = {};
        if (mi) { mi->GetMeteringChannelCount(&mc); if (mc <= 8) mi->GetChannelsPeakValues(mc, pk); }
        ComPtr<ISimpleAudioVolume> sv; sc.As(&sv); BOOL mute = 0; float vol = 0; if (sv) { sv->GetMute(&mute); sv->GetMasterVolume(&vol); }
        LPWSTR sid = nullptr; sc2->GetSessionIdentifier(&sid);
        wprintf(L"  pid=%5lu %-24s state=%d meterCh=%u mute=%d vol=%.2f peaks=", pid, ProcName(pid).c_str(), (int)st, mc, mute, vol);
        for (UINT c = 0; c < mc && c < 8; c++) wprintf(L"%.3f ", pk[c]);
        wprintf(L"\n      id=%s\n", sid ? sid : L"");
        CoTaskMemFree(sid);
    }
    return 0;
}

class ActivateHandler : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler> {
public:
    HANDLE evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HRESULT result = E_FAIL;
    ComPtr<IAudioClient> client;
    STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT hrAct = E_FAIL; ComPtr<IUnknown> unk;
        HRESULT h = op->GetActivateResult(&hrAct, &unk);
        if (SUCCEEDED(h) && SUCCEEDED(hrAct)) result = unk.As(&client); else result = FAILED(h) ? h : hrAct;
        SetEvent(evt);
        return S_OK;
    }
};

static ComPtr<ISimpleAudioVolume> SessionVolumeFor(const wchar_t* dev, DWORD pid) {
    auto d = FindDevice(dev); if (!d) return nullptr;
    ComPtr<IAudioSessionManager2> sm; d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &sm);
    ComPtr<IAudioSessionEnumerator> se; sm->GetSessionEnumerator(&se);
    int n = 0; se->GetCount(&n);
    for (int i = 0; i < n; i++) {
        ComPtr<IAudioSessionControl> sc; se->GetSession(i, &sc); ComPtr<IAudioSessionControl2> sc2; sc.As(&sc2);
        DWORD p = 0; sc2->GetProcessId(&p);
        if (p == pid) { ComPtr<ISimpleAudioVolume> sv; sc.As(&sv); return sv; }
    }
    return nullptr;
}

static int Capture(DWORD pid, int ch, int secs, const wchar_t* muteDev) {
    AUDIOCLIENT_ACTIVATION_PARAMS ap = {};
    ap.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    ap.ProcessLoopbackParams.TargetProcessId = pid;
    ap.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT pv = {}; pv.vt = VT_BLOB; pv.blob.cbSize = sizeof(ap); pv.blob.pBlobData = (BYTE*)&ap;
    auto h = Microsoft::WRL::Make<ActivateHandler>();
    ComPtr<IActivateAudioInterfaceAsyncOperation> op;
    HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &pv, h.Get(), &op);
    if (FAILED(hr)) { wprintf(L"activate call failed %08x\n", hr); return 1; }
    WaitForSingleObject(h->evt, 5000);
    if (FAILED(h->result)) { wprintf(L"activate failed %08x\n", h->result); return 1; }
    auto ac = h->client;
    auto f = FloatFmt(ch, 48000);
    hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM, 200000, 0, (WAVEFORMATEX*)&f, nullptr);
    if (FAILED(hr)) { wprintf(L"initialize (%d ch float 48k) failed %08x\n", ch, hr); return 1; }
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr); ac->SetEventHandle(ev);
    ComPtr<IAudioCaptureClient> cc; ac->GetService(IID_PPV_ARGS(&cc));
    ac->Start();
    wprintf(L"capturing pid %lu (%s) as %d ch float 48k\n", pid, ProcName(pid).c_str(), ch);
    ComPtr<ISimpleAudioVolume> sv; if (muteDev) sv = SessionVolumeFor(muteDev, pid);
    if (muteDev && !sv) wprintf(L"(no session for pid on mute device)\n");
    std::vector<double> acc(ch, 0.0); UINT64 frames = 0, total = 0; int silentPk = 0;
    ULONGLONG t0 = GetTickCount64(), last = t0; int phase = 0;
    while (GetTickCount64() - t0 < (ULONGLONG)secs * 1000) {
        WaitForSingleObject(ev, 100);
        UINT32 pk = 0;
        while (SUCCEEDED(cc->GetNextPacketSize(&pk)) && pk) {
            BYTE* p; UINT32 n; DWORD fl;
            if (FAILED(cc->GetBuffer(&p, &n, &fl, nullptr, nullptr))) break;
            if (!(fl & AUDCLNT_BUFFERFLAGS_SILENT)) { float* s = (float*)p; for (UINT32 i = 0; i < n; i++) for (int c = 0; c < ch; c++) acc[c] += (double)s[i * ch + c] * s[i * ch + c]; }
            else silentPk++;
            frames += n; total += n; cc->ReleaseBuffer(n);
        }
        ULONGLONG now = GetTickCount64();
        double t = (now - t0) / 1000.0;
        if (sv) {
            if (phase == 0 && t >= 3) { sv->SetMute(TRUE, nullptr); wprintf(L"--- session MUTED\n"); phase = 1; }
            else if (phase == 1 && t >= 6) { sv->SetMute(FALSE, nullptr); wprintf(L"--- session unmuted\n"); phase = 2; }
            else if (phase == 2 && t >= 8) { sv->SetMasterVolume(0.0f, nullptr); wprintf(L"--- session volume 0\n"); phase = 3; }
            else if (phase == 3 && t >= 11) { sv->SetMasterVolume(1.0f, nullptr); wprintf(L"--- session volume 1\n"); phase = 4; }
        }
        if (now - last >= 500) {
            wprintf(L"t=%5.1fs frames=%6llu silentPk=%d rms dBFS:", t, frames, silentPk);
            for (int c = 0; c < ch; c++) { double r = frames ? sqrt(acc[c] / frames) : 0; wprintf(L" %6.1f", r > 1e-9 ? 20 * log10(r) : -180.0); acc[c] = 0; }
            wprintf(L"\n"); frames = 0; silentPk = 0; last = now;
        }
    }
    ac->Stop();
    if (sv) { sv->SetMute(FALSE, nullptr); sv->SetMasterVolume(1.0f, nullptr); }
    wprintf(L"total frames %llu\n", total);
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (argc >= 4 && !wcscmp(argv[1], L"tone")) return Tone(argv[2], _wtoi(argv[3]));
    if (argc >= 3 && !wcscmp(argv[1], L"sessions")) return Sessions(argv[2]);
    if (argc >= 5 && !wcscmp(argv[1], L"capture")) return Capture((DWORD)_wtoi(argv[2]), _wtoi(argv[3]), _wtoi(argv[4]), argc >= 6 ? argv[5] : nullptr);
    wprintf(L"usage: spike tone <dev> <secs> | sessions <dev> | capture <pid> <ch> <secs> [muteDev]\n");
    return 2;
}
