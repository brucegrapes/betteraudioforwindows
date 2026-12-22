// BetterAudioForWindows DSP: stereo -> 5.1 frequency-domain upmixer plus bass management,
// dialogue EQ, room reflections, speaker distance compensation, night compressor and a safety
// limiter.
// Header-only so the offline test can include it directly.
#pragma once
#include <cmath>
#include <complex>
#include <vector>
#include <cstring>
#include <algorithm>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstdint>

namespace dsp {

constexpr double kPi = 3.14159265358979323846;
using cpx = std::complex<float>;

// ----------------------------------------------------------------------------------------------
// Parameters
// ----------------------------------------------------------------------------------------------
enum ParamId {
    P_MASTER, P_FRONT, P_CENTER, P_FOCUS, P_DIALOG,
    P_SURR, P_SDELAY, P_SHICUT, P_WRAP, P_MATRIX, P_SPACE,
    P_LFE, P_XOVER, P_BASS, P_BASSF, P_PUNCH, P_REDIRECT,
    P_NIGHT, P_SUBLOW, P_SUBPOL, P_SUBALIGN, P_COUNT
};

struct ParamInfo {
    const char* id; const char* label; const char* unit; const char* group;
    float min, max, step, def; const char* help;
};

inline const ParamInfo kParams[P_COUNT] = {
    {"master",   "Master level",          "dB",  "output",   -20, 6,   0.5f, 0,   "Level of everything BetterAudioForWindows plays."},
    {"front",    "Front level",           "dB",  "front",    -12, 6,   0.5f, 0,   "Front left/right level. Full mode only (in Fill mode the app's own audio plays the fronts)."},
    {"center",   "Centre level",          "dB",  "centre",   -30, 6,   0.5f, 0,   "Level of the dialogue/centre channel. -30 dB turns the centre off and keeps voices in the fronts."},
    {"focus",    "Centre focus",          "%",   "centre",   0,   100, 1,    55,  "Higher = only clearly centred sounds (voices) go to the centre. Lower = a wider centre image."},
    {"dialog",   "Dialogue clarity",      "dB",  "centre",   0,   9,   0.5f, 2,   "Presence lift around 2.8 kHz on the centre channel."},
    {"surround", "Surround level",        "dB",  "surround", -30, 6,   0.5f, -2,  "Level of the rear speakers."},
    {"sdelay",   "Surround delay",        "ms",  "surround", 0,   30,  1,    10,  "Extra delay on the rears (Full mode). In Fill mode the rears already arrive about 50-70 ms behind the fronts."},
    {"shicut",   "Surround high cut",     "kHz", "surround", 3,   20,  0.5f, 7,   "Low-pass on the rears; matrix decoders traditionally roll the rears off at 7 kHz."},
    {"wrap",     "Wrap-around",           "%",   "surround", 0,   100, 1,    0,   "Copies the full front image into the rears for an all-around sound."},
    {"matrix",   "Matrix surround",       "%",   "surround", 0,   100, 1,    100, "Steers out-of-phase (matrix-encoded) content to the rears, Pro Logic style."},
    {"space",    "Hall / room",           "%",   "surround", 0,   100, 1,    15,  "Adds early reflections of a large room to the rears."},
    {"lfe",      "Subwoofer level",       "dB",  "bass",     -30, 12,  0.5f, 0,   "Subwoofer level. With small front speakers it carries all the bass below the crossover: set it so low notes sound as loud as the rest."},
    {"xover",    "Crossover",             "Hz",  "bass",     40,  200, 5,    80,  "Bass below this goes to the subwoofer. 80 Hz is the THX reference for bookshelf speakers; small PC satellites usually need 100-150 Hz. Fill mode stops the subwoofer at 80 Hz."},
    {"bass",     "Bass boost",            "dB",  "bass",     0,   12,  0.5f, 0,   "Low-shelf bass lift. 0 = flat, as recorded."},
    {"bassf",    "Bass boost corner",     "Hz",  "bass",     40,  160, 5,    80,  "Corner frequency of the bass shelf."},
    {"punch",    "Punch (55 Hz)",         "dB",  "bass",     0,   8,   0.5f, 0,   "Kick-drum emphasis on the subwoofer. A narrow boost: more than 2 dB tends to sound like one booming note."},
    {"redirect", "Small front speakers",  "",    "bass",     0,   1,   1,    1,   "Full mode. On (recommended with a subwoofer, as Sony and KEF advise): bass below the crossover moves from every speaker to the subwoofer through matched, in-phase crossovers, so it is never played twice. Off (Large): the fronts keep their bass and the subwoofer adds a copy, louder but boomier."},
    {"night",    "Night mode",            "%",   "output",   0,   100, 1,    0,   "Compresses loud peaks so quiet dialogue and loud effects sit closer together."},
    {"sublow",   "Subwoofer low limit",   "Hz",  "bass",     15,  60,  1,    25,  "Removes rumble below what the subwoofer can play cleanly (24 dB/octave). Set it near your subwoofer's lowest rated frequency; small PC subwoofers usually stop around 35-40 Hz."},
    {"subpol",   "Invert subwoofer",      "",    "bass",     0,   1,   1,    0,   "Flips the subwoofer's polarity. Try it if bass around the crossover sounds thin at your seat: the subwoofer and the fronts are cancelling there."},
    {"subalign", "Subwoofer time alignment", "ms", "bass",   -10, 10,  0.5f, 0,   "Full mode: plays the subwoofer earlier (-) or later (+) than the other speakers, on top of the Room page distances, like the LFE Time Alignment of Sony receivers. Use it if kick drums sound detached from the bass."},
};

struct Preset { const char* id; const char* name; const char* basis; const char* desc; float v[P_COUNT]; };

//                                      master front centre focus dialog surr sdelay shicut wrap matrix space  lfe xover bass bassf punch redirect night sublow subpol subalign
// Bass is flat in every preset except Bass Boost, and managed like an AV receiver with small speakers
// (Sony's recommended setup with a subwoofer): one in-phase crossover, nothing played twice.
inline const Preset kPresets[] = {
    {"cinema",   "Cinema",      "Dolby Pro Logic II Movie-style matrix decode",
     "Focused centre dialogue, ambience and matrix surround to the rears with a 7 kHz roll-off and 10 ms delay. Bass below 80 Hz managed to the subwoofer and kept flat.",
                                        {0,    0,    0,     55,   2,     -2,  10,    7,     0,   100,   15,    0,  80,   0,   80,   0,    1,       0,    25,   0,     0}},
    {"hall",     "Cinema Hall", "Sony DCS / Cinema Studio-style room emulation",
     "Big-room early reflections in the rears and a gentle wrap for a dubbing-stage sense of space.",
                                        {0,    0,    0,     50,   1.5f,  0,   15,    9,     15,  80,    60,    1,  80,   0,   70,   0,    1,       0,    25,   0,     0}},
    {"bass",     "Bass Boost",  "Harman-style +6 dB bass shelf, 120 Hz Dolby LFE band",
     "Strong but clean low end: +6 dB shelf at 105 Hz, all bass up to 120 Hz managed to the subwoofer, a touch of punch at 55 Hz, rumble below 30 Hz removed, 3 dB of headroom.",
                                        {-3,   0,    -2,    50,   1,     -1,  10,    12,    35,  50,    10,    0,  120,  6,   105,  1,    1,       0,    30,   0,     0}},
    {"music",    "Music",       "Pro Logic II Music-style (wide centre, panorama)",
     "Wide centre so vocals stay natural, soft rears with some wrap-around, no extra delay.",
                                        {0,    0,    -3,    30,   0,     -4,  0,     10,    20,  60,    25,    0,  80,   0,   90,   0,    1,       0,    25,   0,     0}},
    {"dialogue", "Dialogue",    "Dialogue enhancement (anime, TV, YouTube talk)",
     "Strong centre focus and presence lift, quieter rears and sub, light compression.",
                                        {0,    0,    2,     70,   5,     -6,  10,    7,     0,   60,    0,     -3, 100,  0,   80,   0,    1,       20,   25,   0,     0}},
    {"night",    "Night",       "Late-night listening",
     "Heavy compression, clear centre, low subwoofer.",
                                        {0,    0,    1,     60,   4,     -6,  10,    7,     0,   50,    0,     -8, 80,   0,   80,   0,    1,       80,   25,   0,     0}},
};
constexpr int kPresetCount = (int)(sizeof(kPresets) / sizeof(kPresets[0]));

inline const Preset* FindPreset(const char* id) {
    for (int i = 0; i < kPresetCount; i++) if (!strcmp(kPresets[i].id, id)) return &kPresets[i];
    return nullptr;
}
inline void DefaultParams(float* p) { for (int i = 0; i < P_COUNT; i++) p[i] = kPresets[0].v[i]; }
// Bit test, because /fp:fast lets the compiler assume isfinite() is always true.
inline bool Finite(float v) { uint32_t u; memcpy(&u, &v, 4); return (u & 0x7f800000u) != 0x7f800000u; }
inline float ClampParam(int id, float v) { if (!Finite(v)) return kParams[id].def; return std::min(kParams[id].max, std::max(kParams[id].min, v)); }

// ----------------------------------------------------------------------------------------------
// Building blocks
// ----------------------------------------------------------------------------------------------
struct FFT {
    int n = 0, logn = 0;
    std::vector<cpx> tw; std::vector<int> rev;
    void init(int N) {
        n = N; logn = 0; while ((1 << logn) < n) logn++;
        tw.resize(n / 2);
        for (int i = 0; i < n / 2; i++) { double a = -2 * kPi * i / n; tw[i] = cpx((float)cos(a), (float)sin(a)); }
        rev.resize(n);
        for (int i = 0; i < n; i++) { int r = 0; for (int b = 0; b < logn; b++) if (i & (1 << b)) r |= 1 << (logn - 1 - b); rev[i] = r; }
    }
    void run(cpx* x, bool inverse) const {
        for (int i = 0; i < n; i++) if (i < rev[i]) std::swap(x[i], x[rev[i]]);
        for (int len = 2; len <= n; len <<= 1) {
            int half = len >> 1, step = n / len;
            for (int i = 0; i < n; i += len) {
                for (int j = 0; j < half; j++) {
                    cpx w = tw[j * step];
                    if (inverse) w = cpx(w.real(), -w.imag());
                    cpx a = x[i + j], b = x[i + j + half];
                    cpx t(b.real() * w.real() - b.imag() * w.imag(), b.real() * w.imag() + b.imag() * w.real());
                    x[i + j] = cpx(a.real() + t.real(), a.imag() + t.imag());
                    x[i + j + half] = cpx(a.real() - t.real(), a.imag() - t.imag());
                }
            }
        }
    }
};

struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void set(double B0, double B1, double B2, double A0, double A1, double A2) {
        b0 = (float)(B0 / A0); b1 = (float)(B1 / A0); b2 = (float)(B2 / A0); a1 = (float)(A1 / A0); a2 = (float)(A2 / A0);
    }
    static double cf(double fs, double f) { return std::min(f, fs * 0.45); }
    void lowpass(double fs, double f, double q) { double w = 2 * kPi * cf(fs, f) / fs, c = cos(w), al = sin(w) / (2 * q); set((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al); }
    void highpass(double fs, double f, double q) { double w = 2 * kPi * cf(fs, f) / fs, c = cos(w), al = sin(w) / (2 * q); set((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al); }
    void peak(double fs, double f, double q, double db) {
        double A = pow(10, db / 40), w = 2 * kPi * cf(fs, f) / fs, c = cos(w), al = sin(w) / (2 * q);
        set(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    }
    void lowshelf(double fs, double f, double db) {
        double A = pow(10, db / 40), w = 2 * kPi * cf(fs, f) / fs, c = cos(w), s = sin(w);
        double al = s / 2 * sqrt(2.0); // shelf slope S = 1
        double sa = 2 * sqrt(A) * al;
        set(A * ((A + 1) - (A - 1) * c + sa), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sa),
            (A + 1) + (A - 1) * c + sa, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sa);
    }
    void flat() { b0 = 1; b1 = b2 = a1 = a2 = 0; }
    inline float process(float x) { float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    void reset() { z1 = z2 = 0; }
};

// 4th-order Linkwitz-Riley = two cascaded Butterworth sections.
struct LR4 {
    Biquad s1, s2;
    void lowpass(double fs, double f) { s1.lowpass(fs, f, 0.70710678); s2.lowpass(fs, f, 0.70710678); }
    void highpass(double fs, double f) { s1.highpass(fs, f, 0.70710678); s2.highpass(fs, f, 0.70710678); }
    inline float process(float x) { return s2.process(s1.process(x)); }
    void reset() { s1.reset(); s2.reset(); }
};

struct Delay {
    std::vector<float> buf; int w = 0;
    void init(int maxDelay) { buf.assign((size_t)maxDelay + 2, 0.f); w = 0; }
    inline void push(float x) { buf[w] = x; if (++w >= (int)buf.size()) w = 0; }
    inline float tap(int d) const { int i = w - 1 - d; while (i < 0) i += (int)buf.size(); return buf[i]; } // tap(0) = newest
    void clear() { std::fill(buf.begin(), buf.end(), 0.f); }
};

inline float DbToLin(float db) { return powf(10.f, db / 20.f); }

// Look-ahead peak limiter (gain computer; the caller delays the audio by delay() samples).
// The gain is the minimum needed over look-ahead + hold, released exponentially, then averaged over
// the look-ahead, so it has already reached the needed value when the peak arrives: no clipping and
// no abrupt gain steps. The hold must span half a cycle of the lowest frequency, otherwise the gain
// follows the waveform itself and adds harmonics (audible as unnatural, "farty" bass).
class PeakLimiter {
public:
    void init(int fs, int lookahead, float holdMs, float releaseMs, float ceiling) {
        la_ = std::max(1, lookahead); win_ = la_ + (int)(holdMs * fs / 1000.f); ceil_ = ceiling;
        rel_ = 1.f - expf(-1000.f / (releaseMs * fs));
        val_.assign((size_t)win_ + 1, 1.f); idx_.assign((size_t)win_ + 1, 0); head_ = count_ = 0; t_ = 0;
        box_.assign(la_, 1.f); sum_ = la_; bp_ = 0; g_ = 1.f; last_ = 1.f;
    }
    int delay() const { return la_ - 1; }
    float gain() const { return last_; }
    float next(float peak) {
        const int cap = win_ + 1;
        float need = peak > ceil_ ? ceil_ / peak : 1.f;
        while (count_ && val_[(head_ + count_ - 1) % cap] >= need) count_--;       // sliding minimum
        int e = (head_ + count_) % cap; val_[e] = need; idx_[e] = t_; count_++;
        if (idx_[head_] <= t_ - win_) { head_ = (head_ + 1) % cap; count_--; }
        t_++;
        float target = val_[head_];
        if (target < g_) g_ = target; else g_ += (target - g_) * rel_;
        sum_ += (double)g_ - box_[bp_]; box_[bp_] = g_; if (++bp_ >= la_) bp_ = 0;
        return last_ = std::min(1.f, (float)(sum_ / la_));
    }
private:
    int la_ = 1, win_ = 1, head_ = 0, count_ = 0, bp_ = 0; int64_t t_ = 0;
    float ceil_ = 1, rel_ = 0, g_ = 1, last_ = 1; double sum_ = 1;
    std::vector<float> val_, box_; std::vector<int64_t> idx_;
};

// Variable-ratio resampler for ratios within about 0.1 % of 1: absorbs the difference between the
// clock an app's audio is captured on and the clock of the speakers (typically 10-200 ppm), which
// would otherwise empty or overfill the buffer in between. 32-tap Kaiser-windowed sinc.
class DriftResampler {
public:
    static constexpr int kCh = 6, kTaps = 32, kPhases = 512;
    void init(int maxBlock) {
        coef_.resize((size_t)(kPhases + 1) * kTaps);
        auto i0 = [](double x) { double s = 1, t = 1; for (int k = 1; k < 30; k++) { t *= x / (2 * k) * x / (2 * k); s += t; } return s; };
        const double beta = 8.0;
        for (int p = 0; p <= kPhases; p++) {
            double sum = 0, c[kTaps];
            for (int k = 0; k < kTaps; k++) {
                double x = k - (kTaps / 2 - 1) - (double)p / kPhases, u = x / (kTaps / 2);
                double sinc = fabs(x) < 1e-9 ? 1 : sin(kPi * x) / (kPi * x);
                sum += c[k] = sinc * (fabs(u) >= 1 ? 0 : i0(beta * sqrt(1 - u * u)) / i0(beta));
            }
            for (int k = 0; k < kTaps; k++) coef_[(size_t)p * kTaps + k] = (float)(c[k] / sum);
        }
        buf_.assign((size_t)(maxBlock * 2 + 4 * kTaps) * kCh, 0.f);
        reset();
    }
    void reset() { std::fill(buf_.begin(), buf_.end(), 0.f); have_ = kTaps / 2 - 1; pos_ = 0; }
    // input frames that must be appended before produce(n, ratio)
    int needed(int n, double ratio) const { return std::max(0, (int)(pos_ + (n - 1) * ratio) + kTaps - have_); }
    float* tail() { return &buf_[(size_t)have_ * kCh]; }     // write needed() frames here, then commit()
    void commit(int frames) { have_ += frames; }
    void produce(float* out, int n, double ratio) {
        for (int i = 0; i < n; i++) {
            double x = pos_ + i * ratio; int ip = (int)x;
            double ph = (x - ip) * kPhases; int p = (int)ph; float f = (float)(ph - p);
            const float *a = &coef_[(size_t)p * kTaps], *b = a + kTaps, *s = &buf_[(size_t)ip * kCh];
            float acc[kCh] = {};
            for (int k = 0; k < kTaps; k++, s += kCh) { float c = a[k] + f * (b[k] - a[k]); for (int ch = 0; ch < kCh; ch++) acc[ch] += c * s[ch]; }
            memcpy(out + (size_t)i * kCh, acc, sizeof acc);
        }
        pos_ += n * ratio;
        int drop = std::min((int)pos_, have_); pos_ -= drop; have_ -= drop;
        memmove(buf_.data(), &buf_[(size_t)drop * kCh], sizeof(float) * kCh * have_);
    }
private:
    std::vector<float> coef_, buf_; int have_ = 0; double pos_ = 0;
};

// Keeps the smallest buffer margin seen in each half second at a set point by nudging the resampling
// ratio (at most 0.1 %, far below audible pitch change). Watching the minimum, not the average, makes
// it independent of how the capture packets line up with the output period.
class DriftControl {
public:
    static constexpr int kTarget = 640;   // one 10 ms packet (its timing can slip a whole packet) + 3.3 ms
    void reset() { minM_ = INT32_MAX; n_ = 0; ratio_ = goal_ = 1.0; }
    double ratio() const { return ratio_; }
    void update(int marginFrames, int n) {
        minM_ = std::min(minM_, marginFrames); n_ += n;
        if (n_ >= 24000) { goal_ = 1.0 + std::max(-1e-3, std::min(1e-3, (minM_ - kTarget) * 4e-6)); minM_ = INT32_MAX; n_ = 0; }
        ratio_ += (goal_ - ratio_) * 0.05;
    }
private:
    int minM_ = INT32_MAX, n_ = 0; double ratio_ = 1.0, goal_ = 1.0;
};

// 5.1 -> 7.1 (FL FR C LFE BL BR SL SR): the surrounds are shared at equal power between the side and
// the back pair, with the back pair 10 ms later so the two do not comb-filter into one phantom image.
class SurroundExpander {
public:
    void init(int fs) { d_ = fs / 100; for (auto& b : back_) b.init(d_ + 1); }
    void process(const float* in6, float* out8, int n) {
        const float g = 0.70710678f;
        for (int i = 0; i < n; i++, in6 += 6, out8 += 8) {
            for (int c = 0; c < 4; c++) out8[c] = in6[c];
            for (int c = 0; c < 2; c++) { back_[c].push(in6[4 + c]); out8[4 + c] = g * back_[c].tap(d_); out8[6 + c] = g * in6[4 + c]; }
        }
    }
private:
    Delay back_[2]; int d_ = 480;
};

// ----------------------------------------------------------------------------------------------
// Room layout and speaker compensation, as AV receivers do it from speaker distances:
//  * delay: nearer speakers are delayed so every speaker's sound reaches the seat together;
//  * level: inverse-distance law (-6 dB per doubling), so nearer speakers are turned down.
// Coordinates are metres: x across the room, y from the front wall (screen) towards the back.
// Channel order FL FR C LFE RL RR. The subwoofer gets the delay only: its level at the seat is
// dominated by room modes, not distance, so it is set by ear with the Subwoofer level control.
// ----------------------------------------------------------------------------------------------
static const float kSpeedOfSound = 343.f;     // m/s at about 20 C
static const float kRoomMaxDelayMs = 40.f;    // ~13.7 m of path difference

struct RoomLayout {
    float w = 4.5f, d = 4.0f;                 // room width / depth
    float lx = 2.25f, ly = 2.4f;              // listening seat
    float sx[6] = {}, sy[6] = {};             // speakers
    bool comp = true;                         // compensation on/off
    RoomLayout() { Reset(); }

    // Standard layout, ITU-R BS.775: all speakers 1.8 m from the seat, fronts at +-30 deg, centre
    // at 0, surrounds at +-110; subwoofer front right. Equal distances = no compensation.
    void Reset() {
        w = 4.5f; d = 4.0f; lx = 2.25f; ly = 2.4f; comp = true;
        const float r = 1.8f, ang[6] = {-30, 30, 0, 45, -110, 110};
        for (int i = 0; i < 6; i++) {
            float a = ang[i] * (float)kPi / 180.f;
            sx[i] = lx + r * sinf(a); sy[i] = ly - r * cosf(a);
        }
    }
    void Clamp() {
        auto cl = [](float v, float a, float b) { return Finite(v) ? std::min(b, std::max(a, v)) : a; };
        w = cl(w, 2.f, 15.f); d = cl(d, 2.f, 15.f);
        lx = cl(lx, 0.f, w); ly = cl(ly, 0.f, d);
        for (int i = 0; i < 6; i++) { sx[i] = cl(sx[i], 0.f, w); sy[i] = cl(sy[i], 0.f, d); }
    }
    // "w,d,comp,lx,ly,x0,y0,...,x5,y5" (17 numbers), used by settings.ini and the dashboard API.
    std::string ToCsv() const {
        char b[512]; int n = snprintf(b, sizeof b, "%.2f,%.2f,%d,%.2f,%.2f", w, d, comp ? 1 : 0, lx, ly);
        for (int i = 0; i < 6; i++) n += snprintf(b + n, sizeof b - n, ",%.2f,%.2f", sx[i], sy[i]);
        return b;
    }
    bool FromCsv(const std::string& s) {
        float v[17]; int k = 0; const char* p = s.c_str();
        while (*p && k < 17) { char* e; v[k] = strtof(p, &e); if (e == p) return false; k++; p = e; if (*p == ',') p++; }
        if (k != 17) return false;
        RoomLayout r; r.w = v[0]; r.d = v[1]; r.comp = v[2] >= 0.5f; r.lx = v[3]; r.ly = v[4];
        for (int i = 0; i < 6; i++) { r.sx[i] = v[5 + 2 * i]; r.sy[i] = v[6 + 2 * i]; }
        r.Clamp(); *this = r; return true;
    }
};

struct RoomComp { float dist[6], angle[6], delayMs[6], gainDb[6]; };

// fill = true: the app plays FL/FR itself, so nothing can be delayed relative to them (and our
// channels already arrive 50-70 ms late); only the levels of what BetterAudioForWindows adds are matched,
// relative to the average front distance (limited to -12..+6 dB).
// fill = false: all six channels are ours; delays align everything to the farthest speaker and
// levels are only ever reduced (relative to the farthest main speaker), so nothing can clip.
inline RoomComp ComputeRoom(const RoomLayout& r, bool fill) {
    RoomComp c = {};
    for (int i = 0; i < 6; i++) {
        float dx = r.sx[i] - r.lx, dy = r.sy[i] - r.ly;
        c.dist[i] = std::max(0.3f, sqrtf(dx * dx + dy * dy));
        c.angle[i] = atan2f(dx, -dy) * 180.f / (float)kPi;   // 0 = straight ahead, + = right
    }
    if (!r.comp) return c;
    if (!fill) {
        float dmax = 0, dmaxMain = 0;
        for (int i = 0; i < 6; i++) { dmax = std::max(dmax, c.dist[i]); if (i != 3) dmaxMain = std::max(dmaxMain, c.dist[i]); }
        for (int i = 0; i < 6; i++) {
            c.delayMs[i] = std::min(kRoomMaxDelayMs, (dmax - c.dist[i]) / kSpeedOfSound * 1000.f);
            c.gainDb[i] = i == 3 ? 0.f : std::max(-12.f, 20.f * log10f(c.dist[i] / dmaxMain));
        }
    } else {
        float dref = 0.5f * (c.dist[0] + c.dist[1]);
        for (int i = 2; i < 6; i++) if (i != 3) c.gainDb[i] = std::min(6.f, std::max(-12.f, 20.f * log10f(c.dist[i] / dref)));
    }
    return c;
}

// ----------------------------------------------------------------------------------------------
// Upmixer: stereo in -> FL FR C LFE RL RR out (interleaved 6ch).
// fill = true: the original stereo is still playing on the fronts and everything added arrives
// late, so only voice-free ambience (rears) and deep bass (LFE, <= 80 Hz) are produced; FL/FR and
// the centre stay silent.
// ----------------------------------------------------------------------------------------------
class Upmixer {
public:
    void init(int fs, int fftSize, bool fillMode) {
        fs_ = fs; N = fftSize; H = N / 4; fill_ = fillMode;
        fft_.init(N);
        win_.resize(N);
        for (int i = 0; i < N; i++) win_[i] = (float)sqrt(0.5 * (1 - cos(2 * kPi * i / N)));
        inL_.assign(N, 0); inR_.assign(N, 0);
        for (auto& a : acc_) a.assign(N, 0);
        for (auto& r : ready_) r.assign(H, 0);
        Z_.assign(N, cpx()); P_.assign(N, cpx());
        int nb = N / 2 + 1;
        sLL_.assign(nb, 0); sRR_.assign(nb, 0); sLR_.assign(nb, cpx());
        XL_.assign(nb, cpx()); XR_.assign(nb, cpx());
        cLL_.assign(nb + 1, 0); cRR_.assign(nb + 1, 0); cRe_.assign(nb + 1, 0); cIm_.assign(nb + 1, 0);
        for (auto& s : spec_) s.assign(nb, cpx());
        rampC_.resize(nb); rampA_.resize(nb);
        for (int k = 0; k < nb; k++) {
            float f = (float)k * fs_ / N;
            rampC_[k] = std::min(1.f, std::max(0.f, (f - 90.f) / 90.f));
            rampA_[k] = std::min(1.f, std::max(0.f, (f - 80.f) / 120.f));
        }
        alpha_ = (float)exp(-(double)H / (fs_ * 0.03));
        pos_ = 0;
        origL_.init(N + 4); origR_.init(N + 4);
        sDelL_.init(fs_ * 32 / 1000 + 4); sDelR_.init(fs_ * 32 / 1000 + 4);
        refl_.init(fs_ * 80 / 1000 + 4);
        const float tl[6] = {11.3f, 17.9f, 23.5f, 31.7f, 41.2f, 53.9f}, tr[6] = {12.7f, 19.4f, 26.1f, 29.3f, 44.8f, 58.6f};
        const float tg[6] = {0.45f, 0.38f, 0.32f, 0.26f, 0.20f, 0.14f};
        for (int i = 0; i < 6; i++) { tapL_[i] = (int)(tl[i] * fs_ / 1000); tapR_[i] = (int)(tr[i] * fs_ / 1000); tapG_[i] = tg[i]; }
        reflLp_.lowpass(fs_, 5000, 0.707);
        reflHp_.highpass(fs_, 150, 0.707);
        compEnv_ = 0;
        // Fill mode is already late against the app's own fronts, so its look-ahead stays short.
        const int la = fill_ ? fs_ / 750 : fs_ * 3 / 1000;
        limMain_.init(fs_, la, 5, 120, kCeiling); limLfe_.init(fs_, la, 30, 300, kCeiling);
        for (auto& d : limDl_) d.init(la);
        for (auto& d : dryDl_) d.init(la);
        for (int i = 0; i < 6; i++) gCur_[i] = 0;
        bypassCur_ = 0;
        const int maxRoom = (int)(kRoomMaxDelayMs * fs_ / 1000.f) + 4;
        roomBase_ = RoomComp{};
        for (int i = 0; i < 6; i++) { roomDl_[i].init(maxRoom); rdCur_[i] = rdNext_[i] = 0; rxf_[i] = 1.f; rg_[i] = rgT_[i] = 1.f; }
        for (auto& d : roomDry_) d.init(maxRoom);
        xfStep_ = 1.f / (0.010f * fs_);
        float p[P_COUNT]; DefaultParams(p); setParams(p, true);
    }

    // Per-speaker distance compensation (see ComputeRoom). Safe to call while audio runs.
    void setRoom(const RoomComp& rc) { roomBase_ = rc; applyRoom(); }

    // Room delays plus the subwoofer time alignment (Full mode): a later subwoofer delays it, an
    // earlier one delays the other five instead.
    void applyRoom() {
        const int maxD = (int)(kRoomMaxDelayMs * fs_ / 1000.f);
        const float align = fill_ ? 0.f : prm_[P_SUBALIGN];
        for (int ch = 0; ch < 6; ch++) {
            float ms = roomBase_.delayMs[ch] + (ch == 3 ? std::max(0.f, align) : std::max(0.f, -align));
            int ds = std::min(maxD, std::max(0, (int)lroundf(ms * fs_ / 1000.f)));
            if (ds != rdNext_[ch]) {
                if (rxf_[ch] < 1.f && rxf_[ch] >= 0.5f) rdCur_[ch] = rdNext_[ch];   // keep the dominant tap
                rdNext_[ch] = ds;
                rxf_[ch] = ds == rdCur_[ch] ? 1.f : 0.f;
            }
            rgT_[ch] = DbToLin(roomBase_.gainDb[ch]);
        }
    }

    int latency() const { return N + limMain_.delay(); }   // Full mode, input to output
    int lookahead() const { return limMain_.delay(); }
    bool fill() const { return fill_; }

    void setParams(const float* p, bool force = false) {
        bool same = !force && memcmp(p, prm_, sizeof(prm_)) == 0;
        if (same) return;
        memcpy(prm_, p, sizeof(prm_));
        double fs = fs_;
        float xo = prm_[P_XOVER];
        lfeHp_.highpass(fs, prm_[P_SUBLOW]);   // subsonic: 4th order, keeps small subwoofers clean
        // the same filter on the fronts keeps them in phase with the subwoofer through the crossover
        // (on its own it would turn the subwoofer's phase 30-50 degrees at 80 Hz); costs the fronts < 0.1 dB
        for (int i = 0; i < 2; i++) frontSub_[i].highpass(fs, prm_[P_SUBLOW]);
        // Fill mode: the sub arrives late too, so keep it below voice fundamentals (~85 Hz and up).
        lfeLp_.lowpass(fs, fill_ ? std::min(xo, 80.f) : xo);
        lfeShelf_.lowshelf(fs, prm_[P_BASSF], prm_[P_BASS]);
        lfePunch_.peak(fs, 55, 1.1, prm_[P_PUNCH]);
        for (int i = 0; i < 2; i++) { frontShelf_[i].lowshelf(fs, prm_[P_BASSF], prm_[P_BASS]); frontHp_[i].highpass(fs, xo); rearHp_[i].highpass(fs, xo); rearLp_[i].lowpass(fs, prm_[P_SHICUT] * 1000.0, 0.70710678); }
        centerHp_.highpass(fs, xo);
        dialog_.peak(fs, 2800, 0.8, prm_[P_DIALOG]);
        redirect_ = prm_[P_REDIRECT] >= 0.5f && !fill_;
        float cdb = prm_[P_CENTER] <= -29.9f ? -200.f : prm_[P_CENTER];
        float sdb = prm_[P_SURR] <= -29.9f ? -200.f : prm_[P_SURR];
        float ldb = prm_[P_LFE] <= -29.9f ? -200.f : prm_[P_LFE];
        centerLin_ = DbToLin(cdb);
        surrLin_ = DbToLin(sdb);
        remC_ = std::min(1.f, centerLin_);
        remS_ = std::min(1.f, surrLin_) * 0.7f;
        gamma_ = 0.5f + 2.5f * prm_[P_FOCUS] / 100.f;
        wrap_ = fill_ ? 0.f : prm_[P_WRAP] / 100.f;   // wrap copies voices too: Full mode only
        matrix_ = prm_[P_MATRIX] / 100.f;
        space_ = prm_[P_SPACE] / 100.f;
        sdelay_ = fill_ ? 0 : (int)(prm_[P_SDELAY] * fs_ / 1000.f);
        float master = DbToLin(prm_[P_MASTER]);
        gTgt_[0] = gTgt_[1] = fill_ ? 0.f : DbToLin(prm_[P_FRONT]) * master;
        // Fill mode: everything added arrives 50-70 ms after the app's own fronts. A late copy of a
        // voice is heard as an echo at any useful level, so Fill adds no centre at all; voices stay
        // in the fronts and only delay-tolerant ambience (rears) and deep bass (sub) are added.
        gTgt_[2] = fill_ ? 0.f : centerLin_ * master;
        gTgt_[3] = (prm_[P_SUBPOL] >= 0.5f ? -1.f : 1.f) * DbToLin(ldb) * master;   // polarity flip ramps through zero, no click
        // Small fronts (Full mode): the subwoofer replaces the bass of both fronts, so it gets their sum
        // (LR4 low-pass + LR4 high-pass on the fronts add up flat and in phase). Otherwise it adds a copy.
        lfeSum_ = redirect_ ? 1.f : 0.5f;
        gTgt_[4] = gTgt_[5] = surrLin_ * master;
        night_ = prm_[P_NIGHT] / 100.f;
        compThr_ = -12.f - 18.f * night_;
        compRatio_ = 1.f + 4.f * night_;
        compMakeup_ = std::min(12.f, -compThr_ * (1.f - 1.f / compRatio_) * 0.6f);
        masterLin_ = master;
        applyRoom();
    }

    void setBypass(bool b) { bypass_ = b; }

    // in: interleaved stereo (n frames), out: interleaved 6ch (n frames), overwritten.
    void process(const float* in, float* out, int n) {
        const float smooth = 0.0015f;
        const float atkC = expf(-1.f / (0.003f * fs_)), relC = expf(-1.f / (0.25f * fs_));
        for (int i = 0; i < n; i++) {
            float L = in[2 * i], R = in[2 * i + 1];
            inL_[N - H + pos_] = L; inR_[N - H + pos_] = R;
            float fl = ready_[0][pos_], fr = ready_[1][pos_], c = ready_[2][pos_], sl = ready_[3][pos_], sr = ready_[4][pos_];
            origL_.push(L); origR_.push(R);
            float oL = origL_.tap(N), oR = origR_.tap(N); // aligned with the STFT output
            if (++pos_ == H) { frame(); pos_ = 0; }

            // fronts
            if (fill_) { fl = fr = 0; }
            else if (redirect_) { fl = frontSub_[0].process(frontHp_[0].process(fl)); fr = frontSub_[1].process(frontHp_[1].process(fr));
                // the bass shelf reaches above the crossover: shape both sides of it alike
                if (prm_[P_BASS] > 0.01f) { fl = frontShelf_[0].process(fl); fr = frontShelf_[1].process(fr); } }
            else if (prm_[P_BASS] > 0.01f) { fl = frontShelf_[0].process(fl); fr = frontShelf_[1].process(fr); }
            // centre
            c = dialog_.process(c);
            if (redirect_) c = centerHp_.process(c);
            // rears + room reflections. The reflections are fed from the difference of the rear
            // (ambience) signals, which holds no centred content, so dialogue never gets echoes.
            float rs = reflHp_.process(reflLp_.process(0.5f * (sl - sr)));
            refl_.push(rs);
            if (space_ > 0.001f) {
                float al = 0, ar = 0;
                for (int t = 0; t < 6; t++) { al += tapG_[t] * refl_.tap(tapL_[t]); ar += tapG_[t] * refl_.tap(tapR_[t]); }
                sl += space_ * 0.6f * al; sr += space_ * 0.6f * ar;
            }
            sDelL_.push(sl); sDelR_.push(sr);
            sl = sDelL_.tap(sdelay_); sr = sDelR_.tap(sdelay_);
            sl = rearLp_[0].process(sl); sr = rearLp_[1].process(sr);
            if (redirect_) { sl = rearHp_[0].process(sl); sr = rearHp_[1].process(sr); }
            // LFE. Full mode: from the input aligned with the STFT output, so it stays in phase with the
            // fronts. Fill mode: straight from the input, which removes the STFT delay (N samples) from
            // the subwoofer: it already arrives late against the app's own fronts.
            float lsrc = fill_ ? 0.5f * (L + R) : lfeSum_ * (oL + oR);
            float lfe = lfePunch_.process(lfeShelf_.process(lfeLp_.process(lfeHp_.process(lsrc))));

            float y[6] = {fl, fr, c, lfe, sl, sr};
            for (int ch = 0; ch < 6; ch++) { gCur_[ch] += (gTgt_[ch] - gCur_[ch]) * smooth; y[ch] *= gCur_[ch]; }

            // room compensation: per-speaker delay and level (crossfaded over 10 ms when a delay
            // changes, so dragging a speaker never clicks). The A/B "original" path gets the same
            // front compensation so comparing does not jump in time or level.
            roomDry_[0].push(oL); roomDry_[1].push(oR);
            float dryC[2] = {0, 0};
            for (int ch = 0; ch < 6; ch++) {
                roomDl_[ch].push(y[ch]);
                rg_[ch] += (rgT_[ch] - rg_[ch]) * smooth;
                float a = rxf_[ch];
                float v = roomDl_[ch].tap(rdCur_[ch]);
                if (a < 1.f) v = (1.f - a) * v + a * roomDl_[ch].tap(rdNext_[ch]);
                if (ch < 2) {
                    float dv = roomDry_[ch].tap(rdCur_[ch]);
                    if (a < 1.f) dv = (1.f - a) * dv + a * roomDry_[ch].tap(rdNext_[ch]);
                    dryC[ch] = dv * rg_[ch];
                }
                if (a < 1.f) { a += xfStep_; if (a >= 1.f) { a = 1.f; rdCur_[ch] = rdNext_[ch]; } rxf_[ch] = a; }
                y[ch] = v * rg_[ch];
            }
            float pk = 0;
            for (int ch = 0; ch < 6; ch++) pk = std::max(pk, fabsf(y[ch]));

            // night compressor (linked)
            if (night_ > 0.001f) {
                float lvl = pk;
                compEnv_ = lvl > compEnv_ ? atkC * compEnv_ + (1 - atkC) * lvl : relC * compEnv_ + (1 - relC) * lvl;
                float edb = 20.f * log10f(compEnv_ + 1e-9f);
                float gr = edb > compThr_ ? (compThr_ + (edb - compThr_) / compRatio_) - edb : 0.f;
                float g = DbToLin(gr + compMakeup_);
                pk = 0;
                for (int ch = 0; ch < 6; ch++) { y[ch] *= g; pk = std::max(pk, fabsf(y[ch])); }
            }
            // safety limiters (look-ahead, -0.5 dBFS ceiling): one linked across the five main channels,
            // a separate one for the subwoofer so heavy bass never ducks dialogue.
            float pkMain = 0;
            for (int ch = 0; ch < 6; ch++) if (ch != 3) pkMain = std::max(pkMain, fabsf(y[ch]));
            const float gm = limMain_.next(pkMain), gl = limLfe_.next(fabsf(y[3]));
            const int ld = limMain_.delay();
            for (int ch = 0; ch < 6; ch++) { limDl_[ch].push(y[ch]); y[ch] = limDl_[ch].tap(ld); }
            for (int ch = 0; ch < 2; ch++) { dryDl_[ch].push(dryC[ch]); dryC[ch] = dryDl_[ch].tap(ld); }
            bypassCur_ += ((bypass_ ? 1.f : 0.f) - bypassCur_) * 0.002f;
            float wet = 1.f - bypassCur_, dry = bypassCur_;
            for (int ch = 0; ch < 6; ch++) {
                float v = y[ch] * (ch == 3 ? gl : gm) * wet;
                if (!fill_ && ch < 2) v += dry * dryC[ch] * masterLin_;
                v = std::max(-1.f, std::min(1.f, v));
                out[6 * i + ch] = v;
            }
        }
    }

    float limiterGain() const { return std::min(limMain_.gain(), limLfe_.gain()); }

private:
    void frame() {
        for (int i = 0; i < N; i++) Z_[i] = cpx(inL_[i] * win_[i], inR_[i] * win_[i]);
        fft_.run(Z_.data(), false);
        const int nb = N / 2 + 1;
        const float a = alpha_, b = 1.f - alpha_;
        const float r2 = 0.70710678f;
        // 1) split the packed FFT into L/R spectra and update the time-smoothed cross spectra
        for (int k = 0; k < nb; k++) {
            cpx zk = Z_[k], zn = std::conj(Z_[(N - k) & (N - 1)]);
            cpx XL(0.5f * (zk.real() + zn.real()), 0.5f * (zk.imag() + zn.imag()));
            cpx d(zk.real() - zn.real(), zk.imag() - zn.imag());
            cpx XR(0.5f * d.imag(), -0.5f * d.real()); // (zk - zn) / 2i
            XL_[k] = XL; XR_[k] = XR;
            float pL = XL.real() * XL.real() + XL.imag() * XL.imag();
            float pR = XR.real() * XR.real() + XR.imag() * XR.imag();
            cpx cr(XL.real() * XR.real() + XL.imag() * XR.imag(), XL.imag() * XR.real() - XL.real() * XR.imag()); // XL * conj(XR)
            sLL_[k] = a * sLL_[k] + b * pL; sRR_[k] = a * sRR_[k] + b * pR;
            sLR_[k] = cpx(a * sLR_[k].real() + b * cr.real(), a * sLR_[k].imag() + b * cr.imag());
        }
        // 2) prefix sums so the statistics can also be averaged across neighbouring bins
        cLL_[0] = cRR_[0] = cRe_[0] = cIm_[0] = 0;
        for (int k = 0; k < nb; k++) {
            cLL_[k + 1] = cLL_[k] + sLL_[k]; cRR_[k + 1] = cRR_[k] + sRR_[k];
            cRe_[k + 1] = cRe_[k] + sLR_[k].real(); cIm_[k + 1] = cIm_[k] + sLR_[k].imag();
        }
        // 3) masks
        for (int k = 0; k < nb; k++) {
            cpx XL = XL_[k], XR = XR_[k];
            int w = k < 6 ? 0 : (k < 24 ? 1 : 2);
            int k0 = std::max(0, k - w), k1 = std::min(nb - 1, k + w);
            double LL = cLL_[k1 + 1] - cLL_[k0], RR = cRR_[k1 + 1] - cRR_[k0];
            double re = cRe_[k1 + 1] - cRe_[k0], im = cIm_[k1 + 1] - cIm_[k0];
            double e = LL + RR + 1e-20;
            double mag = sqrt(re * re + im * im);
            float coh = (float)std::min(1.0, mag / sqrt(LL * RR + 1e-30));
            float bal = (float)(2.0 * sqrt(LL * RR) / e);           // 1 = equal energy both sides, 0 = one side silent
            float simC = (float)std::min(1.0, std::max(0.0, 2.0 * re / e));
            float simS = (float)std::min(1.0, std::max(0.0, -2.0 * re / e));
            float wC = powf(simC, gamma_) * rampC_[k];
            float wS = simS * rampA_[k] * matrix_;
            float amb = sqrtf(std::max(0.f, 1.f - coh) * bal) * rampA_[k];
            cpx M((XL.real() + XR.real()) * r2, (XL.imag() + XR.imag()) * r2);
            float gF = sqrtf(std::max(0.f, 1.f - wC * remC_ - wS * remS_));
            float gC = sqrtf(wC);
            // Ambience estimate with the common (centre/voice) part removed. With L = V + A_L and
            // R = V + A_R, the Wiener estimate of V is kc * (L + R), kc = P_V / (2 P_V + P_A), where
            // P_V = Re S_LR and P_V + P_A = (S_LL + S_RR) / 2. A voice sharing a bin with wide music
            // therefore stays out of the rears even when the ambience mask is partly open.
            double pv = std::max(0.0, re);
            float kc = (float)(pv / (pv + 0.5 * (LL + RR) + 1e-30));
            cpx S = XL + XR;
            cpx XLa = XL - S * kc, XRa = XR - S * kc;
            float gA = std::min(1.f, amb * (1.f - wrap_) + sqrtf(wS));
            spec_[0][k] = XL * gF; spec_[1][k] = XR * gF;
            spec_[2][k] = M * gC;
            spec_[3][k] = XLa * gA + XL * wrap_; spec_[4][k] = XRa * gA + XR * wrap_;
        }
        const float scale = 1.f / (2.f * N);
        synth(spec_[0], spec_[1], 0, 1, scale);
        synth(spec_[3], spec_[4], 3, 4, scale);
        synth(spec_[2], spec_[2], 2, -1, scale);
        for (int c = 0; c < 5; c++) {
            memcpy(ready_[c].data(), acc_[c].data(), sizeof(float) * H);
            memmove(acc_[c].data(), acc_[c].data() + H, sizeof(float) * (N - H));
            std::fill(acc_[c].begin() + (N - H), acc_[c].end(), 0.f);
        }
        memmove(inL_.data(), inL_.data() + H, sizeof(float) * (N - H));
        memmove(inR_.data(), inR_.data() + H, sizeof(float) * (N - H));
    }

    // Inverse-transform two real spectra at once (A in the real part, B in the imaginary part).
    void synth(const std::vector<cpx>& A, const std::vector<cpx>& B, int outA, int outB, float scale) {
        const int half = N / 2;
        const bool hasB = outB >= 0;
        for (int k = 0; k <= half; k++) {
            cpx a = A[k], bb = hasB ? B[k] : cpx();
            P_[k] = cpx(a.real() - bb.imag(), a.imag() + bb.real()); // a + i*b
            if (k > 0 && k < half) P_[N - k] = cpx(a.real() + bb.imag(), -a.imag() + bb.real()); // conj(a) + i*conj(b)
        }
        fft_.run(P_.data(), true);
        float* ya = acc_[outA].data();
        float* yb = hasB ? acc_[outB].data() : nullptr;
        for (int i = 0; i < N; i++) {
            float w = win_[i] * scale;
            ya[i] += P_[i].real() * w;
            if (yb) yb[i] += P_[i].imag() * w;
        }
    }

    int fs_ = 48000, N = 1024, H = 256, pos_ = 0;
    bool fill_ = false, redirect_ = false, bypass_ = false;
    FFT fft_;
    std::vector<float> win_, inL_, inR_, sLL_, sRR_, rampC_, rampA_;
    std::vector<float> acc_[5], ready_[5];
    std::vector<cpx> Z_, P_, sLR_, spec_[5], XL_, XR_;
    std::vector<double> cLL_, cRR_, cRe_, cIm_;
    float alpha_ = 0.8f;
    float prm_[P_COUNT] = {};
    float centerLin_ = 1, surrLin_ = 1, remC_ = 1, remS_ = 0.7f, gamma_ = 1, wrap_ = 0, matrix_ = 1, space_ = 0, masterLin_ = 1;
    int sdelay_ = 0;
    float gTgt_[6] = {}, gCur_[6] = {};
    Biquad lfeShelf_, lfePunch_, frontShelf_[2], rearLp_[2], dialog_, reflLp_, reflHp_;
    LR4 lfeHp_, lfeLp_, frontHp_[2], frontSub_[2], rearHp_[2], centerHp_;
    RoomComp roomBase_ = {};
    float lfeSum_ = 0.5f;
    Delay origL_, origR_, sDelL_, sDelR_, refl_;
    int tapL_[6] = {}, tapR_[6] = {}; float tapG_[6] = {};
    Delay roomDl_[6], roomDry_[2];
    int rdCur_[6] = {}, rdNext_[6] = {};
    float rxf_[6] = {1, 1, 1, 1, 1, 1}, rg_[6] = {1, 1, 1, 1, 1, 1}, rgT_[6] = {1, 1, 1, 1, 1, 1}, xfStep_ = 0.002f;
    float night_ = 0, compThr_ = -12, compRatio_ = 1, compMakeup_ = 0, compEnv_ = 0, bypassCur_ = 0;
    static constexpr float kCeiling = 0.944f;
    PeakLimiter limMain_, limLfe_;
    Delay limDl_[6], dryDl_[2];
};

// Pink noise (Paul Kellet's economy filter) for the speaker test.
struct PinkNoise {
    float b0 = 0, b1 = 0, b2 = 0; unsigned s = 22222;
    float next() {
        s = s * 1664525u + 1013904223u;
        float w = ((s >> 9) * (1.0f / 8388608.0f)) * 2.f - 1.f;
        b0 = 0.99765f * b0 + w * 0.0990460f; b1 = 0.96300f * b1 + w * 0.2965164f; b2 = 0.57000f * b2 + w * 1.0526913f;
        return (b0 + b1 + b2 + w * 0.1848f) * 0.18f;
    }
};

} // namespace dsp
