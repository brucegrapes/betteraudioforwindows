// Test helper: plays a tone per channel on a named output, for end-to-end checks on silent devices.
//   tone.exe "Steam Streaming" <channels 2|6> <seconds> <amp0,amp1,...> [child]
// "child" starts a second copy as a child process playing the same (parent/child capture check).
// It refuses any output whose name does not contain "Steam Streaming", so it can never be heard.
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <cmath>
#include <cstdio>
using Microsoft::WRL::ComPtr;

int wmain(int argc, wchar_t** argv) {
    if (argc < 5) return 2;
    std::wstring match = argv[1]; int ch = _wtoi(argv[2]), secs = _wtoi(argv[3]);
    if (match.find(L"Steam Streaming") == std::wstring::npos || (ch != 2 && ch != 6)) { puts("refused"); return 2; }
    float amp[6] = {}; { wchar_t* p = argv[4]; for (int i = 0; i < ch && *p; i++) { amp[i] = wcstof(p, &p); if (*p == L',') p++; } }
    PROCESS_INFORMATION pi = {};
    if (argc > 5) {
        std::wstring cmd = L"\"" + std::wstring(argv[0]) + L"\" \"" + match + L"\" " + argv[2] + L" " + argv[3] + L" " + argv[4];
        STARTUPINFOW si = {}; si.cb = sizeof si;
        CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IMMDeviceEnumerator> en; CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    ComPtr<IMMDeviceCollection> col; if (!en || FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col))) return 1;
    ComPtr<IMMDevice> dev; UINT n = 0; col->GetCount(&n);
    for (UINT i = 0; i < n && !dev; i++) {
        ComPtr<IMMDevice> d; col->Item(i, &d); ComPtr<IPropertyStore> ps; PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && wcsstr(v.pwszVal, match.c_str())) dev = d;
        PropVariantClear(&v);
    }
    if (!dev) { puts("no such output"); return 1; }
    WAVEFORMATEXTENSIBLE f = {}; f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE; f.Format.nChannels = (WORD)ch; f.Format.nSamplesPerSec = 48000; f.Format.wBitsPerSample = 32;
    f.Format.nBlockAlign = (WORD)(4 * ch); f.Format.nAvgBytesPerSec = 48000 * 4 * ch; f.Format.cbSize = 22; f.Samples.wValidBitsPerSample = 32;
    f.dwChannelMask = ch == 6 ? 0x3F : 3; f.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    ComPtr<IAudioClient> ac; ComPtr<IAudioRenderClient> rc; UINT32 buf = 0;
    HRESULT hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &ac);
    if (SUCCEEDED(hr)) hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 1000000, 0, &f.Format, nullptr);
    if (SUCCEEDED(hr)) hr = ac->GetBufferSize(&buf);
    if (SUCCEEDED(hr)) hr = ac->GetService(IID_PPV_ARGS(&rc));
    if (SUCCEEDED(hr)) hr = ac->Start();
    if (FAILED(hr)) { printf("audio error %08x\n", (unsigned)hr); return 1; }
    ULONGLONG end = GetTickCount64() + secs * 1000ull; double t = 0;
    while (GetTickCount64() < end) {
        UINT32 pad = 0; if (FAILED(ac->GetCurrentPadding(&pad))) break;
        UINT32 m = buf - pad; BYTE* p;
        if (m && SUCCEEDED(rc->GetBuffer(m, &p))) {
            float* o = (float*)p;
            for (UINT32 i = 0; i < m; i++, t++) for (int c = 0; c < ch; c++) o[i * ch + c] = amp[c] * (float)sin(6.283185307179586 * 500 * t / 48000);
            rc->ReleaseBuffer(m, 0);
        }
        Sleep(20);
    }
    if (pi.hProcess) { WaitForSingleObject(pi.hProcess, 3000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
    return 0;
}
