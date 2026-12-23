// BetterAudioForWindows surround demo: a short piece made of separate sound objects, each panned
// around the user's own speakers while it plays.
//  * demo\score.txt lists the sounds, where each one is at which time and the text on screen. The
//    engine and the dashboard's visuals both use it, so what is seen is what is played.
//  * demo\*.flac are the sounds (WAV works too). Everything is read, checked and converted before
//    playback starts; Player::render() never allocates, locks or touches a file.
// Header-only so the offline test can include it directly.
#pragma once
#include "dsp.h"
#include <atomic>
#include <memory>
#include <map>
#include <intrin.h>

namespace demo {

using dsp::DbToLin;
using dsp::Finite;

constexpr size_t kMaxFileBytes = 32u << 20;            // one sound file
constexpr size_t kMaxSamples = 40000000;               // all sounds together, after conversion (160 MB)
constexpr size_t kMaxObjects = 64, kMaxKeys = 256, kMaxTexts = 64;
constexpr float kOffDb = -60.f;                        // "off" and anything this low is exact silence
constexpr float kCeilingDb = -3.f;                     // peak limit of the demo, before the volume
constexpr float kStopFadeMs = 150.f;
constexpr double kEnvStep = 0.025;                     // seconds per step of the level curve for the visuals

inline float Lin(float db) { return db <= kOffDb + 0.01f ? 0.f : DbToLin(db); }

// ----------------------------------------------------------------------------------------------
// WAV files: PCM 16/24-bit or 32-bit float, mono or stereo
// ----------------------------------------------------------------------------------------------
struct Wav { int rate = 0, ch = 0; std::vector<float> s; size_t frames() const { return ch ? s.size() / ch : 0; } };

inline bool ReadAll(const std::wstring& path, size_t limit, std::vector<uint8_t>& out, std::string& err) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { err = "file is missing"; return false; }
    bool ok = _fseeki64(f, 0, SEEK_END) == 0; long long n = ok ? _ftelli64(f) : -1;
    if (n < 0 || _fseeki64(f, 0, SEEK_SET) != 0) { fclose(f); err = "file cannot be read"; return false; }
    if ((unsigned long long)n > limit) { fclose(f); err = "file is too large"; return false; }
    out.resize((size_t)n);
    ok = n == 0 || fread(out.data(), 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (!ok) err = "file cannot be read";
    return ok;
}

inline bool ParseWav(const std::vector<uint8_t>& d, Wav& w, std::string& err) {
    auto u16 = [&](size_t p) { return (uint32_t)d[p] | (uint32_t)d[p + 1] << 8; };
    auto u32 = [&](size_t p) { return u16(p) | u16(p + 2) << 16; };
    if (d.size() < 12 || memcmp(&d[0], "RIFF", 4) || memcmp(&d[8], "WAVE", 4)) { err = "not a WAV file"; return false; }
    uint32_t tag = 0, ch = 0, rate = 0, bits = 0, align = 0; size_t data = 0, bytes = 0; bool haveFmt = false, haveData = false;
    for (size_t p = 12; p + 8 <= d.size();) {
        const uint32_t n = u32(p + 4); const size_t b = p + 8;
        if (n > d.size() - b) { err = "file is cut off"; return false; }
        if (!memcmp(&d[p], "fmt ", 4)) {
            if (n < 16 || haveFmt) { err = "bad format header"; return false; }
            tag = u16(b); ch = u16(b + 2); rate = u32(b + 4); align = u16(b + 12); bits = u16(b + 14);
            if (tag == 0xFFFE) {                       // extensible: the real type is in the sub-format GUID
                static const uint8_t kTail[14] = {0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71};
                if (n < 40 || memcmp(&d[b + 26], kTail, 14)) { err = "unsupported format"; return false; }
                tag = u16(b + 24);
            }
            haveFmt = true;
        } else if (!memcmp(&d[p], "data", 4)) {
            if (haveData) { err = "more than one data block"; return false; }
            data = b; bytes = n; haveData = true;
        }
        p = b + n + (n & 1);
    }
    if (!haveFmt || !haveData) { err = "incomplete WAV file"; return false; }
    const bool pcm = tag == 1 && (bits == 16 || bits == 24), flt = tag == 3 && bits == 32;
    if (!pcm && !flt) { err = "must be 16-bit or 24-bit PCM or 32-bit float"; return false; }
    if (ch < 1 || ch > 2) { err = "must be mono or stereo"; return false; }
    if (rate < 8000 || rate > 96000) { err = "sample rate must be 8 to 96 kHz"; return false; }
    if (align != ch * bits / 8 || bytes % align || !bytes) { err = "bad data size"; return false; }
    const size_t n = bytes / (bits / 8);
    w.rate = (int)rate; w.ch = (int)ch; w.s.resize(n);
    for (size_t i = 0; i < n; i++) {
        const uint8_t* q = &d[data + i * (bits / 8)];
        if (bits == 16) w.s[i] = (int16_t)(q[0] | q[1] << 8) / 32768.f;
        else if (bits == 24) w.s[i] = (float)((int32_t)((uint32_t)q[0] << 8 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 24) / 2147483648.0);
        else { float v; memcpy(&v, q, 4); if (!Finite(v) || fabsf(v) > 16.f) { err = "contains invalid samples"; return false; } w.s[i] = v; }
    }
    return true;
}

// ----------------------------------------------------------------------------------------------
// FLAC files (RFC 9639): the same samples as the WAV in about half the size. 16 or 24 bit, mono or
// stereo. Decoded here because not every Windows edition comes with a FLAC decoder.
// ----------------------------------------------------------------------------------------------
struct BitReader {
    const uint8_t* d; size_t size, pos = 0; bool over = false;      // size in bytes, pos in bits; over = read past the end
    BitReader(const uint8_t* data, size_t bytes) : d(data), size(bytes) {}
    uint64_t peek() const {                                         // the next bits from the top down, at least 57 of them
        const size_t p = pos >> 3; uint64_t v = 0;
        if (p + 8 <= size) { memcpy(&v, d + p, 8); v = _byteswap_uint64(v); }
        else for (size_t i = 0; i < 8; i++) v = v << 8 | (p + i < size ? d[p + i] : 0);
        return v << (pos & 7);
    }
    void skip(size_t n) { pos += n; if (pos > size * 8) { over = true; pos = size * 8; } }
    uint32_t get(int n) { if (!n) return 0; const uint32_t v = (uint32_t)(peek() >> (64 - n)); skip(n); return v; }
    int32_t getSigned(int n) { if (!n) return 0; const int64_t v = (int64_t)peek() >> (64 - n); skip(n); return (int32_t)v; }
    uint32_t zeros() {                                              // counts the zeros before the next 1 and passes both
        for (uint32_t c = 0; !over;) {
            unsigned long top; if (_BitScanReverse64(&top, peek())) { skip(64 - top); return c + 63 - top; }
            const uint32_t n = 64 - (uint32_t)(pos & 7); c += n; skip(n);
        }
        return 0;
    }
};

// One channel of one frame: a predictor and what it got wrong (Rice coded).
inline bool FlacChannel(BitReader& b, int bits, int n, int32_t* x) {
    if (b.get(1)) return false;
    const int type = (int)b.get(6); uint32_t unused = 0; if (b.get(1)) unused = 1 + b.zeros();
    if (unused >= (uint32_t)bits) return false;
    bits -= (int)unused;
    if (type == 0) { const int32_t v = b.getSigned(bits); std::fill(x, x + n, v); }
    else if (type == 1) for (int i = 0; i < n; i++) x[i] = b.getSigned(bits);
    else {
        static const int32_t kFixed[5][4] = {{}, {1}, {2, -1}, {3, -3, 1}, {4, -6, 4, -1}};
        const bool lpc = type >= 32; if (!lpc && (type < 8 || type > 12)) return false;
        const int order = lpc ? type - 31 : type - 8; if (order > n) return false;
        int32_t coef[32] = {}; int shift = 0;
        for (int i = 0; i < order; i++) x[i] = b.getSigned(bits);
        if (lpc) {
            const int prec = (int)b.get(4) + 1; shift = b.getSigned(5); if (prec == 16 || shift < 0) return false;
            for (int i = 0; i < order; i++) coef[i] = b.getSigned(prec);
        } else for (int i = 0; i < order; i++) coef[i] = kFixed[order][i];
        const uint32_t method = b.get(2); const int parts = 1 << b.get(4), each = n / parts;
        if (method > 1 || n % parts || each < order) return false;
        for (int p = 0, i = order; p < parts; p++) {
            const int end = (p + 1) * each, k = (int)b.get(method ? 5 : 4);
            if (k == (method ? 31 : 15)) { const int raw = (int)b.get(5); for (; i < end; i++) x[i] = b.getSigned(raw); }
            else for (; i < end; i++) { const uint32_t high = b.zeros(), u = high << k | b.get(k); x[i] = (int32_t)(u >> 1 ^ (0u - (u & 1))); }
            if (b.over) return false;
        }
        for (int i = order; i < n; i++) {
            int64_t s = 0; for (int j = 0; j < order; j++) s += (int64_t)coef[j] * x[i - 1 - j];
            x[i] = (int32_t)((uint32_t)x[i] + (uint32_t)(s >> shift));
        }
    }
    if (unused) for (int i = 0; i < n; i++) x[i] = (int32_t)((uint32_t)x[i] << unused);
    return !b.over;
}

// checkSums is off only in the test, to get damaged data past the checksums and into the decoder.
inline bool ParseFlac(const std::vector<uint8_t>& d, Wav& w, std::string& err, bool checkSums = true) {
    auto be = [&](size_t p, int n) { uint32_t v = 0; for (int i = 0; i < n; i++) v = v << 8 | d[p + i]; return v; };
    if (d.size() < 4 || memcmp(&d[0], "fLaC", 4)) { err = "not a FLAC file"; return false; }
    size_t p = 4; uint64_t total = 0; int bits = 0;
    for (bool first = true, last = false; !last; first = false) {
        if (d.size() - p < 4) { err = "file is cut off"; return false; }
        last = d[p] >> 7 != 0; const int type = d[p] & 127; const size_t n = be(p + 1, 3); p += 4;
        if (n > d.size() - p) { err = "file is cut off"; return false; }
        if (first != (type == 0) || (first && n != 34)) { err = "bad format header"; return false; }
        if (first) { w.rate = (int)(be(p + 10, 3) >> 4); w.ch = (d[p + 12] >> 1 & 7) + 1; bits = ((d[p + 12] & 1) << 4 | d[p + 13] >> 4) + 1; total = (uint64_t)(d[p + 13] & 15) << 32 | be(p + 14, 4); }
        p += n;
    }
    if (bits != 16 && bits != 24) { err = "must be 16-bit or 24-bit"; return false; }
    if (w.ch > 2) { err = "must be mono or stereo"; return false; }
    if (w.rate < 8000 || w.rate > 96000) { err = "sample rate must be 8 to 96 kHz"; return false; }
    if (!total) { err = "bad data size"; return false; }
    if (total > kMaxSamples) { err = "file is too large"; return false; }
    static const std::vector<uint16_t> kCrc = [] { std::vector<uint16_t> t(256); for (int i = 0; i < 256; i++) { uint32_t c = i << 8; for (int k = 0; k < 8; k++) c = c << 1 ^ (c & 0x8000 ? 0x18005 : 0); t[i] = (uint16_t)c; } return t; }();
    auto damaged = [&] { err = "file is damaged"; return false; };
    const float scale = bits == 16 ? 1 / 32768.f : 1 / 8388608.f; const int32_t lim = 1 << (bits - 1);
    std::vector<int32_t> x[2]; w.s.clear();
    for (uint64_t done = 0; done < total;) {
        if (p >= d.size()) { err = "file is cut off"; return false; }
        BitReader b(&d[p], d.size() - p);
        if (b.get(15) != 0x7FFC) return damaged();
        b.get(1); const int size = (int)b.get(4), rate = (int)b.get(4), layout = (int)b.get(4), depth = (int)b.get(3);
        if (b.get(1) || (depth && depth != (bits == 16 ? 4 : 6)) || rate == 15 || !size) return damaged();
        if (layout > 1 && (layout < 8 || layout > 10)) return damaged();
        if ((layout == 0 ? 1 : 2) != w.ch) return damaged();
        const uint32_t lead = b.get(8); int more = 0; while (more < 8 && lead << more & 0x80) more++;      // frame number, not needed
        if (more == 1 || more == 8) return damaged();
        for (int i = 1; i < more; i++) b.get(8);
        const int n = size == 1 ? 192 : size < 6 ? 576 << (size - 2) : size == 6 ? (int)b.get(8) + 1 : size == 7 ? (int)b.get(16) + 1 : 256 << (size - 8);
        if (rate >= 12) b.get(rate == 12 ? 8 : 16);
        b.get(8);                                      // checksum of this header; the one of the whole frame follows
        if ((uint64_t)n > total - done) return damaged();
        for (int c = 0; c < w.ch; c++) { x[c].resize(n); if (!FlacChannel(b, bits + (layout == 9 ? c == 0 : layout >= 8 && c == 1), n, x[c].data())) return damaged(); }
        b.skip((8 - (b.pos & 7)) & 7);
        const size_t body = b.pos >> 3; const uint32_t sum = b.get(16);
        if (b.over) { err = "file is cut off"; return false; }
        if (checkSums) { uint32_t c = 0; for (size_t i = 0; i < body; i++) c = (c << 8 & 0xffff) ^ kCrc[(c >> 8 ^ d[p + i]) & 255]; if (c != sum) return damaged(); }
        const size_t at = w.s.size(); w.s.resize(at + (size_t)n * w.ch); float* o = &w.s[at];
        for (int i = 0; i < n; i++) {
            int64_t l = x[0][i], r = w.ch == 2 ? x[1][i] : 0;
            if (layout == 8) r = l - r;                // left and difference
            else if (layout == 9) l += r;              // difference and right
            else if (layout == 10) { const int64_t m = l * 2 + (r & 1); l = (m + r) >> 1; r = (m - r) >> 1; }      // middle and difference
            if (l < -lim || l >= lim || r < -lim || r >= lim) return damaged();
            *o++ = (float)l * scale; if (w.ch == 2) *o++ = (float)r * scale;
        }
        done += n; p += b.pos >> 3;
    }
    return true;
}
inline bool ParseSound(const std::vector<uint8_t>& d, Wav& w, std::string& err) {
    return d.size() >= 4 && !memcmp(&d[0], "fLaC", 4) ? ParseFlac(d, w, err) : ParseWav(d, w, err);
}

// Rational polyphase resampler (Kaiser-windowed sinc, about 80 dB), used while loading.
inline std::vector<float> Resample(const std::vector<float>& x, int from, int to) {
    if (from == to || x.empty()) return x;
    int a = from, b = to; while (b) { int t = a % b; a = b; b = t; }
    const int L = to / a, M = from / a;
    const double fc = std::min(1.0, (double)to / from) * 0.93; const int half = (int)ceil(32 / std::min(1.0, (double)to / from)), taps = 2 * half;
    auto i0 = [](double v) { double s = 1, t = 1; for (int k = 1; k < 30; k++) { t *= v / (2 * k) * v / (2 * k); s += t; } return s; };
    std::vector<float> h((size_t)L * taps);
    for (int p = 0; p < L; p++) {
        double sum = 0; std::vector<double> c(taps);
        for (int k = 0; k < taps; k++) {
            double t = k - (half - 1) - (double)p / L, u = t / half, z = dsp::kPi * t * fc;
            sum += c[k] = (fabs(z) < 1e-9 ? 1 : sin(z) / z) * (fabs(u) >= 1 ? 0 : i0(8.0 * sqrt(1 - u * u)));
        }
        for (int k = 0; k < taps; k++) h[(size_t)p * taps + k] = (float)(c[k] / sum);
    }
    std::vector<float> in(x.size() + 2 * (size_t)half, 0.f); std::copy(x.begin(), x.end(), in.begin() + half - 1);
    std::vector<float> y((size_t)((uint64_t)x.size() * L / M));
    for (size_t i = 0; i < y.size(); i++) {
        const uint64_t q = (uint64_t)i * M; const float *s = &in[(size_t)(q / L)], *c = &h[(size_t)(q % L) * taps];
        float acc = 0; for (int k = 0; k < taps; k++) acc += s[k] * c[k];
        y[i] = acc;
    }
    return y;
}

// ----------------------------------------------------------------------------------------------
// Score
// ----------------------------------------------------------------------------------------------
enum { K_ANGLE, K_DIST, K_SPREAD, K_GAIN, K_LFE, K_COUNT };
struct Key { double t = 0; bool jump = false, ownLfe = false; int spk = -1, turns = 0; float v[K_COUNT] = {0, 1, 20, 0, kOffDb}, m[K_COUNT] = {}; };   // values and slopes
enum { SRC_MIX, SRC_LEFT, SRC_RIGHT };

struct Object {
    std::string id, name, file, look = "comet", color = "9fd0ff";
    int src = SRC_MIX; bool loop = false, played = false;
    double start = 0, offset = 0, length = 0, fadeIn = 0, fadeOut = 0;      // seconds; length 0 = the whole file
    float gain = 0, main = 0, lfe = kOffDb, room = kOffDb;                  // dB: level, and sends to main speakers / subwoofer / reverb
    std::vector<Key> keys;
    // set while loading
    const std::vector<float>* clip = nullptr; std::string env;
};
struct Text { double from, to; bool big; std::string line, sub; };
struct Cue { double from, to; int ch; };
struct Score {
    double length = 0; float gain = 0, revTime = 2.4f, revLevel = -6, revDamp = 5000;
    std::vector<Object> objects, free;                 // free: the sounds of "Your turn"
    std::vector<Text> texts; std::vector<Cue> speakers; std::string credit;
};

// Slopes for a monotone cubic through the keys (Fritsch-Carlson): smooth motion that never
// overshoots a key. A "jump" key starts a new curve; until then the previous key is held.
inline void MakeSlopes(std::vector<Key>& k) {
    const size_t n = k.size();
    for (int c = 0; c < K_COUNT; c++) for (size_t i = 0; i < n; i++) {
        const bool first = i == 0 || k[i].jump, last = i + 1 == n || k[i + 1].jump;
        if (first || last) { k[i].m[c] = 0; continue; }     // ease in and out of a movement
        const double h0 = k[i].t - k[i - 1].t, h1 = k[i + 1].t - k[i].t, d0 = (k[i].v[c] - k[i - 1].v[c]) / h0, d1 = (k[i + 1].v[c] - k[i].v[c]) / h1;
        k[i].m[c] = d0 * d1 <= 0 ? 0.f : (float)(3 * (h0 + h1) / ((2 * h1 + h0) / d0 + (h1 + 2 * h0) / d1));
    }
}
inline void Pose(const std::vector<Key>& k, double t, float* v) {
    size_t hi = 0; while (hi < k.size() && k[hi].t <= t) hi++;
    if (hi == 0 || hi == k.size() || k[hi].jump) { memcpy(v, k[hi ? hi - 1 : 0].v, sizeof(float) * K_COUNT); return; }
    const Key &a = k[hi - 1], &b = k[hi];
    const float h = (float)(b.t - a.t), u = (float)((t - a.t) / h), u2 = u * u, u3 = u2 * u;
    for (int c = 0; c < K_COUNT; c++) v[c] = (2 * u3 - 3 * u2 + 1) * a.v[c] + (u3 - 2 * u2 + u) * h * a.m[c] + (3 * u2 - 2 * u3) * b.v[c] + (u3 - u2) * h * b.m[c];
}

// Positions given as a speaker name get that speaker's real angle in the user's room (the turn that
// is nearest to its standard angle, plus full turns), so an introduced speaker is really that speaker.
static const char* const kSpk[6] = {"FL", "FR", "C", "LFE", "RL", "RR"};
static const float kNominal[6] = {-30, 30, 0, 0, -110, 110};
inline std::vector<Key> Resolve(std::vector<Key> keys, const float* angle6) {
    for (auto& k : keys) if (k.spk >= 0) k.v[K_ANGLE] = kNominal[k.spk] + remainderf(angle6[k.spk] - kNominal[k.spk], 360.f) + 360.f * k.turns;
    MakeSlopes(keys); return keys;
}

inline bool ParseScore(const std::string& text, Score& sc, std::string& err) {
    int no = 0; bool haveVersion = false; Object* cur = nullptr; bool curFree = false;
    auto fail = [&](const std::string& m) { err = "score.txt line " + std::to_string(no) + ": " + m; return false; };
    auto num = [](const std::string& s, double lo, double hi, double& v) {
        if (s.empty() || s.size() > 24) return false;
        for (char c : s) if (!isdigit((unsigned char)c) && c != '-' && c != '+' && c != '.') return false;
        char* e; v = strtod(s.c_str(), &e); return !*e && Finite((float)v) && v >= lo && v <= hi;
    };
    double beat = 0, beat0 = 0;
    auto when = [&](const std::string& s, double& v) {     // seconds, or beats: b16.5
        if (s.empty() || s[0] != 'b') return num(s, 0, 300, v);
        if (beat <= 0 || !num(s.substr(1), 0, 2000, v)) return false;
        v = beat0 + v * beat; return v <= 300;
    };
    auto level = [&](const std::string& s, float& v) { double x; if (s == "off") { v = kOffDb; return true; } if (!num(s, kOffDb, 12, x)) return false; v = (float)x; return true; };
    auto word = [](const std::string& s, size_t max) {
        if (s.empty() || s.size() > max) return false;
        for (char c : s) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
        return true;
    };
    if (text.size() > (256u << 10)) { err = "score.txt is too large"; return false; }
    for (size_t p = 0; p < text.size();) {
        size_t e = text.find('\n', p); if (e == std::string::npos) e = text.size();
        std::string l = text.substr(p, e - p); p = e + 1; no++;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        // words, "quoted text"; # starts a comment
        std::vector<std::string> w; bool quoted[16] = {};
        for (size_t i = 0; i < l.size();) {
            if (l[i] == ' ' || l[i] == '\t') { i++; continue; }
            if (l[i] == '#') break;
            if (w.size() == 16) return fail("too many words");
            std::string s;
            if (l[i] == '"') {
                size_t q = l.find('"', i + 1); if (q == std::string::npos) return fail("missing closing quote");
                s = l.substr(i + 1, q - i - 1); i = q + 1; quoted[w.size()] = true;
                if (s.size() > 120) return fail("text is too long");
                for (char c : s) if (c < 0x20 || c > 0x7e) return fail("only plain ASCII text is allowed");
            } else while (i < l.size() && l[i] != ' ' && l[i] != '\t') s += l[i++];
            w.push_back(s);
        }
        if (w.empty()) continue;
        const std::string& op = w[0]; const size_t n = w.size(); double a, b, c;
        if (!haveVersion) { if (op != "score" || n != 2 || w[1] != "1") return fail("must start with \"score 1\""); haveVersion = true; continue; }
        if (op == "tempo") { if (n != 3 || !num(w[1], 20, 300, a) || !num(w[2], 0, 60, b)) return fail("tempo needs beats per minute and the time of beat 0"); beat = 60 / a; beat0 = b; }
        else if (op == "length") { if (n != 2 || !when(w[1], sc.length) || sc.length < 1) return fail("length must be 1 to 300 seconds"); }
        else if (op == "gain" && !cur) { if (n != 2 || !num(w[1], -40, 12, a)) return fail("bad gain"); sc.gain = (float)a; }
        else if (op == "reverb") {
            float lv;
            if (n != 4 || !num(w[1], 0.2, 8, a) || !level(w[2], lv) || !num(w[3], 500, 16000, c)) return fail("reverb needs seconds, level in dB and damping in Hz");
            sc.revTime = (float)a; sc.revLevel = lv; sc.revDamp = (float)c;
        } else if (op == "credit") { if (n != 2 || !quoted[1]) return fail("credit needs \"text\""); sc.credit = w[1];
        } else if (op == "text") {
            if (n < 5 || n > 6 || !when(w[1], a) || !when(w[2], b) || b <= a || (w[3] != "small" && w[3] != "big") || !quoted[4] || (n == 6 && !quoted[5])) return fail("text needs from, to, small|big and \"text\"");
            if (sc.texts.size() >= kMaxTexts) return fail("too many texts");
            sc.texts.push_back({a, b, w[3] == "big", w[4], n == 6 ? w[5] : ""});
        } else if (op == "speaker") {
            int ch = -1; for (int i = 0; i < 6; i++) if (n == 4 && w[3] == kSpk[i]) ch = i;
            if (ch < 0 || !when(w[1], a) || !when(w[2], b) || b <= a) return fail("speaker needs from, to and FL, FR, C, LFE, RL or RR");
            if (sc.speakers.size() >= kMaxTexts) return fail("too many speaker lines");
            sc.speakers.push_back({a, b, ch});
        } else if (op == "object" || op == "free") {
            curFree = op == "free";
            if (n < 2 || n > 3 || !word(w[1], 24) || (n == 3 && !quoted[2])) return fail(op + " needs a short lower-case name");
            auto& v = curFree ? sc.free : sc.objects;
            if (v.size() >= (curFree ? 6 : kMaxObjects)) return fail("too many objects");
            for (auto* list : {&sc.objects, &sc.free}) for (auto& o : *list) if (o.id == w[1]) return fail("\"" + w[1] + "\" is used twice");
            v.push_back({}); cur = &v.back(); cur->id = w[1]; cur->name = n == 3 ? w[2] : curFree ? w[1] : ""; cur->loop = curFree;
        } else if (!cur) return fail("unknown entry \"" + op.substr(0, 20) + "\"");
        else if (op == "file") {
            const std::string f = n > 1 ? w[1] : ""; const size_t dot = std::min(f.size(), f.rfind('.')); const std::string kind = f.substr(dot);
            if (n < 2 || n > 3 || (kind != ".flac" && kind != ".wav") || !word(f.substr(0, dot), 40)) return fail("file needs a name like strings.flac or strings.wav (a-z, 0-9, - and _)");
            cur->file = f; cur->src = n < 3 || w[2] == "mix" ? SRC_MIX : w[2] == "left" ? SRC_LEFT : w[2] == "right" ? SRC_RIGHT : -1;
            if (cur->src < 0) return fail("use left, right or mix");
        } else if (op == "play" && !curFree) {
            if (n < 2 || cur->played || !when(w[1], cur->start)) return fail("play needs one start time");
            cur->played = true;
            for (size_t i = 2; i < n; i++) {
                size_t q = w[i].find('='); std::string k = w[i].substr(0, q), v = q == std::string::npos ? "" : w[i].substr(q + 1);
                if (w[i] == "loop") cur->loop = true;
                else if (k == "offset" ? !num(v, 0, 3600, cur->offset) : k == "length" ? !num(v, 0.01, 300, cur->length) : k == "fadein" ? !num(v, 0, 60, cur->fadeIn) : k == "fadeout" ? !num(v, 0, 60, cur->fadeOut) : true)
                    return fail("bad play option \"" + w[i].substr(0, 20) + "\"");
            }
        }
        else if (op == "gain") { if (n != 2 || !num(w[1], kOffDb, 24, a)) return fail("bad gain"); cur->gain = (float)a; }
        else if (op == "main" || op == "lfe" || op == "room") { if (n != 2 || !level(w[1], op == "main" ? cur->main : op == "lfe" ? cur->lfe : cur->room)) return fail(op + " needs a level in dB or off"); }
        else if (op == "look") {
            static const char* kLooks[] = {"comet", "spark", "orb", "drum", "wave", "mist", "none"};
            bool ok = n == 3 && w[2].size() == 6 && w[2].find_first_not_of("0123456789abcdef") == std::string::npos, known = false;
            for (auto k : kLooks) known |= n > 1 && w[1] == k;
            if (!ok || !known) return fail("look needs a style and a colour like 9fd0ff");
            cur->look = w[1]; cur->color = w[2];
        } else if ((op == "at" || op == "jump") && !curFree) {
            Key k; k.jump = op == "jump";
            bool where = n > 2 && num(w[2], -7200, 7200, a);
            for (int i = 0; i < 6 && !where && n > 2; i++) if (i != 3 && w[2].rfind(kSpk[i], 0) == 0) {       // FL, C, FR, RR, RL, or FL+2 = two turns later
                const std::string turns = w[2].substr(strlen(kSpk[i])); double tn = 0;
                if (!turns.empty() && (turns.find('.') != std::string::npos || !num(turns, -20, 20, tn))) continue;
                k.spk = i; k.turns = (int)tn; a = kNominal[i] + 360 * k.turns; where = true;
            }
            if (n < 5 || !when(w[1], k.t) || !where || !num(w[3], -4, 4, b) || !num(w[4], 0, 360, c)) return fail(op + " needs time, angle or speaker, distance and spread");
            k.v[K_ANGLE] = (float)a; k.v[K_DIST] = (float)b; k.v[K_SPREAD] = (float)c;
            for (size_t i = 5; i < n; i++) {
                if (w[i].rfind("gain=", 0) == 0 && num(w[i].substr(5), kOffDb, 24, a)) k.v[K_GAIN] = (float)a;
                else if (w[i].rfind("lfe=", 0) == 0 && level(w[i].substr(4), k.v[K_LFE])) k.ownLfe = true;
                else return fail("bad option \"" + w[i].substr(0, 20) + "\"");
            }
            if (!cur->keys.empty() && k.t <= cur->keys.back().t) return fail("times must increase");
            if (cur->keys.size() >= kMaxKeys) return fail("too many positions");
            cur->keys.push_back(k);
        }
        else return fail("unknown entry \"" + op.substr(0, 20) + "\"");
    }
    if (!haveVersion) { err = "score.txt is empty"; return false; }
    if (sc.length <= 0) { err = "score.txt has no length"; return false; }
    if (sc.objects.empty()) { err = "score.txt has no objects"; return false; }
    for (auto* list : {&sc.objects, &sc.free}) for (auto& o : *list) {
        if (o.file.empty()) { err = "score.txt: object \"" + o.id + "\" has no file"; return false; }
        if (list == &sc.free) continue;
        if (o.keys.empty() || !o.played) { err = "score.txt: object \"" + o.id + "\" needs a play line and at least one position"; return false; }
        if (o.start >= sc.length) { err = "score.txt: object \"" + o.id + "\" starts after the end"; return false; }
        for (auto& k : o.keys) if (!k.ownLfe) k.v[K_LFE] = o.lfe;
    }
    return true;
}

// ----------------------------------------------------------------------------------------------
// Score + sounds, ready to play
// ----------------------------------------------------------------------------------------------
struct Show { Score score; int rate = 48000; std::map<std::pair<std::string, int>, std::vector<float>> clips; };

inline bool LoadShow(const std::wstring& dir, int rate, Show& sh, std::string& err) {
    std::vector<uint8_t> raw; std::string why;
    if (!ReadAll(dir + L"\\score.txt", 256u << 10, raw, why)) { err = "demo\\score.txt: " + why; return false; }
    if (!ParseScore(std::string(raw.begin(), raw.end()), sh.score, err)) return false;
    sh.rate = rate; size_t total = 0; std::map<std::string, Wav> files;
    for (auto* list : {&sh.score.objects, &sh.score.free}) for (auto& o : *list) {
        auto key = std::make_pair(o.file, o.src); auto it = sh.clips.find(key);
        if (it == sh.clips.end()) {
            auto f = files.find(o.file);
            if (f == files.end()) {
                Wav w;       // the name was checked by the parser: letters, digits, - and _ only
                if (!ReadAll(dir + L"\\" + std::wstring(o.file.begin(), o.file.end()), kMaxFileBytes, raw, why) || !ParseSound(raw, w, why)) { err = "demo\\" + o.file + ": " + why; return false; }
                f = files.emplace(o.file, std::move(w)).first;
            }
            const Wav& w = f->second; std::vector<float> m(w.frames());
            total += (size_t)((uint64_t)m.size() * rate / w.rate);
            if (total > kMaxSamples) { err = "the sounds in the demo folder are too long"; return false; }
            for (size_t i = 0; i < m.size(); i++) m[i] = w.ch == 1 ? w.s[i] : o.src == SRC_LEFT ? w.s[2 * i] : o.src == SRC_RIGHT ? w.s[2 * i + 1] : 0.5f * (w.s[2 * i] + w.s[2 * i + 1]);
            it = sh.clips.emplace(key, Resample(m, w.rate, rate)).first;
        }
        o.clip = &it->second;
        const double have = (double)o.clip->size() / rate - o.offset;
        if (have < 0.01) { err = "score.txt: object \"" + o.id + "\" starts after the end of " + o.file; return false; }
        if (!o.loop) o.length = o.length > 0 ? std::min(o.length, have) : have;
        else if (o.length <= 0) o.length = sh.score.length - o.start;
        // level curve for the visuals: one character per step, 1 dB each, '#' = -70 dB
        const size_t step = (size_t)(kEnvStep * rate), from = (size_t)(o.offset * rate), n = o.loop ? o.clip->size() - from : (size_t)(o.length * rate);
        for (size_t p = 0; p < n; p += step) {
            double e = 0; const size_t m = std::min(step, n - p);
            for (size_t i = 0; i < m; i++) { const float v = (*o.clip)[from + p + i]; e += (double)v * v; }
            o.env += (char)('#' + (int)std::max(0.0, std::min(75.0, 70 + 10 * log10(e / m + 1e-12) + 0.5)));
        }
    }
    return true;
}

// ----------------------------------------------------------------------------------------------
// Panner: constant power between neighbouring speakers, for speakers at any angles. A sound covers
// an arc (its spread); each speaker gets the average power of the pairwise pan law over that arc.
// The integral is exact, so total power is always 1, and the gains change smoothly even where two
// speakers share one direction or a gap is wider than 180 degrees.
// ----------------------------------------------------------------------------------------------
class Panner {
public:
    static constexpr int kN = 5;                       // FL FR C RL RR
    void set(const float* angle6) {
        static const int kCh[kN] = {0, 1, 2, 4, 5};
        for (int i = 0; i < kN; i++) { float a = fmodf(angle6[kCh[i]], 360.f); if (a < 0) a += 360.f; if (a >= 360.f) a = 0; int k = i; for (; k && at_[k - 1] > a; k--) { at_[k] = at_[k - 1]; id_[k] = id_[k - 1]; } at_[k] = a; id_[k] = i; }
    }
    // angle in degrees (0 = ahead, + = right), dist 1 = at the speakers, 0 = at the seat, negative =
    // on the other side; spread = width in degrees.
    void gains(float angle, float dist, float spread, float* g) const {
        const float r = fabsf(dist);
        float h = std::min(180.f, std::max(2.f, 0.5f * spread));
        if (r < 1.f) h += (180.f - h) * (1.f - r) * (1.f - r);   // inside the circle a sound widens until, at the seat, it comes from everywhere
        double c = fmod((double)angle + (dist < 0 ? 180.0 : 0.0), 360.0); if (c < 0) c += 360.0;
        const double lo = c - h, hi = c + h; double pw[kN] = {};
        for (int j = 0; j < kN; j++) {
            const int next = (j + 1) % kN; const double w = j + 1 < kN ? at_[j + 1] - at_[j] : at_[0] + 360.0 - at_[j];
            if (w < 1e-4) continue;
            for (double turn = -720; turn <= 360; turn += 360) {
                const double s = at_[j] + turn, u0 = (std::max(lo, s) - s) / w, u1 = (std::min(hi, s + w) - s) / w;
                if (u1 <= u0) continue;
                const double up = 0.5 * (u1 - u0) - (sin(dsp::kPi * u1) - sin(dsp::kPi * u0)) / (2 * dsp::kPi);   // integral of sin^2(pi u / 2)
                pw[id_[next]] += up * w; pw[id_[j]] += (u1 - u0 - up) * w;
            }
        }
        for (int i = 0; i < kN; i++) g[i] = (float)sqrt(std::max(0.0, pw[i] / (2.0 * h)));
    }
private:
    float at_[kN] = {0, 30, 110, 250, 330}; int id_[kN] = {2, 1, 4, 3, 0};
};

// ----------------------------------------------------------------------------------------------
// Reverb: 8-line feedback delay network with five uncorrelated outputs, one per main speaker
// ----------------------------------------------------------------------------------------------
class Reverb {
public:
    void init(int fs, float seconds, float dampHz) {
        static const int kLen[8] = {1447, 1613, 1867, 2053, 2251, 2399, 2657, 2879}, kAp[4] = {229, 173, 613, 449};
        for (int i = 0; i < 8; i++) { n_[i] = (int)((double)kLen[i] * fs / 48000); dl_[i].init(n_[i] + 24); g_[i] = powf(10.f, -3.f * n_[i] / (seconds * fs)); lp_[i] = 0; }
        for (int i = 0; i < 4; i++) { an_[i] = (int)((double)kAp[i] * fs / 48000); ap_[i].init(an_[i]); }
        pre_ = fs * 22 / 1000; preD_.init(pre_);
        a_ = 1.f - expf(-2.f * (float)dsp::kPi * dampHz / fs); hp_.highpass(fs, 140, 0.707);
        s_ = 0; c_ = 1; w_ = 2.f * (float)dsp::kPi * 0.43f / fs;
    }
    inline void process(float x, float* out) {
        static const float kIn[8] = {1, -1, 1, 1, -1, 1, -1, -1};
        static const float kOut[5][8] = {{1, 1, 1, 1, -1, -1, -1, -1}, {1, -1, 1, -1, 1, -1, 1, -1}, {1, 1, -1, -1, 1, 1, -1, -1}, {1, -1, -1, 1, 1, -1, -1, 1}, {1, 1, -1, -1, -1, -1, 1, 1}};
        preD_.push(hp_.process(x)); x = preD_.tap(pre_ - 1);
        for (int i = 0; i < 4; i++) { const float d = ap_[i].tap(an_[i] - 1), v = x + 0.62f * d; ap_[i].push(v); x = d - 0.62f * v; }
        s_ += w_ * c_; c_ -= w_ * s_;                  // slow drift of four lines keeps the tail from ringing on one note
        const float mod[8] = {s_, c_, -s_, -c_, 0, 0, 0, 0};
        float y[8], sum = 0;
        for (int i = 0; i < 8; i++) {
            const float at = n_[i] + (i < 4 ? 9.f * (1.f + mod[i]) : 0.f); const int k = (int)at; const float f = at - k;
            const float d = dl_[i].tap(k - 1) * (1.f - f) + dl_[i].tap(k) * f;
            lp_[i] += a_ * (d - lp_[i]); y[i] = lp_[i] * g_[i]; sum += y[i];
        }
        sum *= 0.25f;
        for (int i = 0; i < 8; i++) dl_[i].push(0.35f * kIn[i] * x + y[i] - sum);
        for (int c = 0; c < 5; c++) { float o = 0; for (int i = 0; i < 8; i++) o += kOut[c][i] * y[i]; out[c] = 0.5f * o; }
    }
private:
    dsp::Delay dl_[8], ap_[4], preD_; dsp::Biquad hp_;
    int n_[8] = {}, an_[4] = {}, pre_ = 1; float g_[8] = {}, lp_[8] = {}, a_ = 1, s_ = 0, c_ = 1, w_ = 0;
};

// ----------------------------------------------------------------------------------------------
// Player. Everything is allocated in the constructor; render() is for the audio thread.
// ----------------------------------------------------------------------------------------------
class Player {
public:
    // room: angles place the sounds, delays and levels compensate the distances exactly as in Full mode.
    // free: "Your turn" - only the looped free sounds, steered with move().
    Player(std::shared_ptr<const Show> show, const dsp::RoomLayout& room, float subLowHz, bool subInvert, bool free = false)
        : show_(std::move(show)), fs_(show_->rate), free_(free) {
        const Score& sc = show_->score; const dsp::RoomComp rc = dsp::ComputeRoom(room, false);
        pan_.set(rc.angle);
        for (int c = 0; c < 6; c++) { roomG_[c] = DbToLin(rc.gainDb[c]); roomN_[c] = (int)lroundf(rc.delayMs[c] * fs_ / 1000.f); roomD_[c].init(roomN_[c] + 1); }
        const int la = fs_ * 3 / 1000; const float ceil = DbToLin(kCeilingDb) * 0.999f;
        limM_.init(fs_, la, 5, 150, ceil); limL_.init(fs_, la, 30, 300, ceil);
        for (auto& d : limD_) d.init(la);
        rev_.init(fs_, sc.revTime, sc.revDamp); revG_ = Lin(sc.revLevel);
        lfeLp_.lowpass(fs_, 120); lfeHp_.highpass(fs_, std::max(20.f, subLowHz)); subSign_ = subInvert ? -1.f : 1.f;
        const float all = DbToLin(sc.gain);
        for (auto& o : free ? sc.free : sc.objects) {
            Voice v; v.s = o.clip->data(); v.n = o.clip->size(); v.off = (size_t)(o.offset * fs_);
            v.start = free ? 0 : (int64_t)(o.start * fs_); v.end = free ? INT64_MAX : v.start + (int64_t)(o.length * fs_);
            if (!o.loop) v.end = std::min(v.end, v.start + (int64_t)(v.n - v.off));
            v.in = std::max(48, (int)(o.fadeIn * fs_)); v.out = std::max(240, (int)(o.fadeOut * fs_));   // never a hard edge, even in the middle of a recording
            v.keys = Resolve(o.keys, rc.angle); v.level = DbToLin(o.gain) * all; v.main = Lin(o.main); v.room = Lin(o.room); v.lfe = Lin(o.lfe);
            voices_.push_back(v);
        }
        end_ = free ? INT64_MAX : (int64_t)(sc.length * fs_); fadeN_ = (int)(kStopFadeMs * fs_ / 1000.f); fade_ = fadeN_;
        keep_ = expf(-1.f / (0.004f * fs_)); keepPos_ = expf(-1.f / (0.030f * fs_)); keepSel_ = expf(-1.f / (0.080f * fs_));
    }
    int delay() const { return limM_.delay(); }        // samples between the demo clock and the output
    double seconds() const { return (double)pos_ / fs_; }

    // any thread
    void stop() { stop_.store(true, std::memory_order_relaxed); }
    bool stopping() const { return stop_.load(std::memory_order_relaxed); }
    void move(float x, float y, int sel) {             // x = right, y = ahead, 1 = at the speakers
        if (!Finite(x) || !Finite(y)) return;
        const float l = std::max(1.f, sqrtf(x * x + y * y) / 1.3f); const float p[2] = {x / l, y / l}; uint64_t u; memcpy(&u, p, 8);
        target_.store(u, std::memory_order_relaxed); sel_.store(sel, std::memory_order_relaxed);
    }

    // audio thread
    bool finished() const { return done_; }
    void render(float* out, int n) {                   // interleaved FL FR C LFE RL RR, overwritten
        while (n > 0) { const int m = std::min(n, (int)kBlock); block(out, m); out += 6 * m; n -= m; }
    }

private:
    static constexpr int kBlock = 64, kBus = 7;        // buses: FL FR C RL RR, LFE, reverb send
    struct Voice {
        std::vector<Key> keys; const float* s = nullptr; size_t n = 0, off = 0; int64_t start = 0, end = 0; int in = 0, out = 0;
        float level = 1, main = 1, lfe = 0, room = 0, sel = 0, g[kBus] = {}; bool live = false;
    };
    void block(float* out, int m) {
        if (done_) { std::fill(out, out + 6 * m, 0.f); return; }
        memset(bus_, 0, sizeof bus_);
        const float k = 1.f - powf(keep_, (float)m), step = 1.f / m;
        if (free_) {
            float t[2]; uint64_t u = target_.load(std::memory_order_relaxed); memcpy(t, &u, 8);
            const float q = 1.f - powf(keepPos_, (float)m); x_ += (t[0] - x_) * q; y_ += (t[1] - y_) * q;
        }
        for (size_t vi = 0; vi < voices_.size(); vi++) {
            Voice& v = voices_[vi];
            if (pos_ + m <= v.start || pos_ >= v.end) continue;
            float tg[kBus] = {};
            {   // gains wanted at the end of this block
                float p[K_COUNT] = {0, 1, 24, 0, 0}, lfe = v.lfe;
                if (free_) {
                    p[K_ANGLE] = atan2f(x_, y_) * 180.f / (float)dsp::kPi; p[K_DIST] = sqrtf(x_ * x_ + y_ * y_);
                    v.sel += ((sel_.load(std::memory_order_relaxed) == (int)vi ? 1.f : 0.f) - v.sel) * (1.f - powf(keepSel_, (float)m));
                } else { Pose(v.keys, (double)(pos_ + m) / fs_, p); lfe = Lin(p[K_LFE]); }
                const float away = 1.f / std::max(1.f, fabsf(p[K_DIST])), lv = v.level * Lin(p[K_GAIN]) * (free_ ? v.sel : 1.f);
                pan_.gains(p[K_ANGLE], p[K_DIST], p[K_SPREAD], tg);
                for (int c = 0; c < 5; c++) tg[c] *= lv * v.main * away;
                tg[5] = lv * lfe * away; tg[6] = lv * v.room * sqrtf(away);   // farther away = relatively more room
            }
            if (!v.live) { v.live = true; memcpy(v.g, tg, sizeof tg); }
            const int a = (int)std::max<int64_t>(0, v.start - pos_), b = (int)std::min<int64_t>(m, v.end - pos_);
            for (int i = a; i < b; i++) {
                const int64_t at = pos_ + i - v.start, left = v.end - pos_ - i;
                float x = v.s[(v.off + (size_t)at) % v.n];
                if (at < v.in) x *= (float)at / v.in;
                if (left < v.out) x *= (float)left / v.out;
                mono_[i] = x;
            }
            for (int c = 0; c < kBus; c++) {
                const float g0 = v.g[c], g1 = g0 + (tg[c] - g0) * k, d = (g1 - g0) * step; v.g[c] = fabsf(g1) < 1e-7f ? 0.f : g1;
                if (g0 == 0.f && g1 == 0.f) continue;
                float* o = bus_[c]; for (int i = a; i < b; i++) o[i] += mono_[i] * (g0 + d * (i + 1));
            }
        }
        if (!free_ && pos_ + m >= end_ - fadeN_) stop();
        const bool stopping = stop_.load(std::memory_order_relaxed);
        const int ld = limM_.delay(); static const int kOut[6] = {0, 1, 2, 5, 3, 4};   // FL FR C LFE RL RR <- buses
        for (int i = 0; i < m; i++) {
            float r[5]; rev_.process(bus_[6][i], r);
            for (int c = 0; c < 5; c++) bus_[c][i] += revG_ * r[c];
            bus_[5][i] = subSign_ * lfeHp_.process(lfeLp_.process(bus_[5][i]));
            float y[6], pk = 0;
            for (int c = 0; c < 6; c++) { roomD_[c].push(bus_[kOut[c]][i] * roomG_[c]); y[c] = roomD_[c].tap(roomN_[c]); if (c != 3) pk = std::max(pk, fabsf(y[c])); }
            const float gm = limM_.next(pk), gl = limL_.next(fabsf(y[3]));
            if (stopping && fade_ > 0) fade_--;
            const float f = fade_ == fadeN_ ? 1.f : 0.5f - 0.5f * cosf((float)dsp::kPi * fade_ / fadeN_);
            for (int c = 0; c < 6; c++) { limD_[c].push(y[c]); out[6 * i + c] = limD_[c].tap(ld) * (c == 3 ? gl : gm) * f; }
        }
        pos_ += m;
        if (fade_ == 0) done_ = true;
    }

    std::shared_ptr<const Show> show_; int fs_; bool free_, done_ = false;
    std::vector<Voice> voices_; Panner pan_; Reverb rev_; dsp::LR4 lfeLp_, lfeHp_;
    dsp::PeakLimiter limM_, limL_; dsp::Delay limD_[6], roomD_[6];
    float roomG_[6] = {}; int roomN_[6] = {};
    float bus_[kBus][kBlock], mono_[kBlock], revG_ = 0, subSign_ = 1, keep_ = 0, keepPos_ = 0, keepSel_ = 0, x_ = 0, y_ = 1;
    int64_t pos_ = 0, end_ = 0; int fadeN_ = 1, fade_ = 1;
    std::atomic<bool> stop_{false}; std::atomic<uint64_t> target_{0x3f80000000000000ull}; std::atomic<int> sel_{0};   // 0, 1: straight ahead
};

} // namespace demo
