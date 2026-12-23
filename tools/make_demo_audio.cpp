// Prepares the sounds of the surround demo. Run it with tools\make_demo_audio.cmd, which also packs the
// WAV files written here into demo\*.flac.
//   make_demo_audio <stems folder> <output folder>
//  * Music: cuts and groups instrument tracks of "New Sunrise" by nene (CC0) into 16-bit files. All
//    tracks share one 104 BPM grid; every file starts 20 ms before a beat, so the score can place it
//    by beat. Two passages are joined: the last build-up (from 89.13 s) and the finale (from 107.60 s).
//    Both follow the same D flat chord, so the finale can follow the build-up directly.
//  * Accents made from scratch: speaker chimes, held notes, whooshes and the subwoofer line.
// Deterministic: the same input gives the same files. Nothing is changed in the stems folder.
#include "../src/demo.h"
#include <functional>
using namespace dsp;
using Buf = std::vector<float>;

static const int SR = 48000;
static const double BEAT = 60 / 104.0, FINALE = 107.596, BUILD = FINALE - 32 * BEAT, PIANO = FINALE - 168 * BEAT, LEAD = 0.020;
static const float TAU = 2.f * (float)kPi;

struct Rng { uint32_t s; explicit Rng(uint32_t seed) : s(seed * 2654435761u + 1) {} float u() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (s >> 8) / 16777216.f; } float b() { return 2 * u() - 1; } };
static float Hz(int midi) { return 440.f * powf(2.f, (midi - 69) / 12.f); }
static float Smooth(float x) { x = std::max(0.f, std::min(1.f, x)); return x * x * (3 - 2 * x); }
static Buf New(double secs) { return Buf((size_t)(secs * SR), 0.f); }
static void Add(Buf& to, const Buf& from, double at, float g = 1) { long p = lround(at * SR); for (size_t i = 0; i < from.size(); i++) { long q = p + (long)i; if (q >= 0 && q < (long)to.size()) to[q] += g * from[i]; } }
static void Filter(Buf& b, std::function<void(Biquad&)> set) { Biquad f; set(f); for (auto& x : b) x = f.process(x); }
static void Fade(Buf& b, double in, double out) { const size_t a = (size_t)(in * SR), z = (size_t)(out * SR), n = b.size(); for (size_t i = 0; i < n; i++) { if (i < a) b[i] *= Smooth((float)i / a); if (n - i < z) b[i] *= Smooth((float)(n - i) / z); } }

// Topology-preserving state variable filter: stable while the cutoff moves
struct Svf {
    float a = 0, b = 0, g = 0, k = 1, lp = 0, bp = 0, hp = 0;
    void set(float f, float q) { g = tanf((float)kPi * std::min(f, SR * 0.45f) / SR); k = 1 / q; }
    void run(float x) { hp = (x - (k + g) * a - b) / (1 + g * (g + k)); bp = g * hp + a; a = g * hp + bp; lp = g * bp + b; b = g * bp + lp; }
};

// ---- instruments -------------------------------------------------------------------------------
// Struck glass / bell: slightly inharmonic partials, each a close pair so it shimmers
static Buf Bell(float f, float vel, double secs, float bright, uint32_t seed) {
    static const float R[8] = {1, 2.004f, 3.012f, 4.18f, 5.43f, 6.79f, 8.21f, 10.1f}, A[8] = {1, .46f, .26f, .17f, .11f, .075f, .045f, .03f}, D[8] = {1.7f, 1.15f, .75f, .5f, .34f, .24f, .17f, .12f};
    Buf b = New(secs); Rng r(seed); const float ds = powf(700 / f, 0.45f);
    for (int k = 0; k < 8; k++) {
        const float fk = f * R[k]; if (fk > 17000) break;
        const double w1 = 2 * kPi * (fk - 0.35 - 0.1 * k) / SR, w2 = 2 * kPi * (fk + 0.35 + 0.13 * k) / SR; const float p1 = TAU * r.u(), p2 = TAU * r.u(), dec = expf(-1.f / (D[k] * ds * SR));
        float e = vel * A[k] * powf(bright, k * 0.55f);
        for (size_t i = 0; i < b.size(); i++, e *= dec) b[i] += e * (float)(0.55 * sin(w1 * i + p1) + 0.45 * sin(w2 * i + p2)) * std::min(1.f, i / (0.0012f * SR));
    }
    Svf n; n.set(std::min(9000.f, f * 5), 1.2f); float e = 0.35f * vel * bright;      // mallet
    for (size_t i = 0; i < b.size() && e > 1e-5f; i++, e *= expf(-1.f / (0.006f * SR))) { n.run(r.b()); b[i] += e * n.bp; }
    Fade(b, 0, 0.08); return b;
}
// Plucked string (Karplus-Strong with pick position, tuned by interpolation, two strings)
static Buf Pluck(float f, float vel, double secs, float damp, uint32_t seed) {
    Buf b = New(secs); Rng r(seed);
    for (int s = 0; s < 2; s++) {
        const float per = SR / (f * (s ? 1.0011f : 0.9994f)) - 0.5f; const int n = (int)per; const float fr = per - n;
        Buf d(n + 2, 0.f); float lp = 0; const float c = 0.25f + 0.6f * vel;
        for (int i = 0; i < n; i++) { lp += c * (r.b() - lp); d[i] = lp; }
        Buf q = d; const int pick = std::max(1, (int)(n * 0.18f)); for (int i = 0; i < n; i++) d[i] = q[i] - 0.85f * q[(i + n - pick) % n];
        const float g = powf(0.001f, per / SR / (damp * powf(220 / f, 0.35f))); int p = 0; float z = 0;
        for (size_t i = 0; i < b.size(); i++) {
            const int a = (p + 2) % (n + 2), a2 = (p + 1) % (n + 2); const float x = d[a] + fr * (d[a2] - d[a]);
            const float y = 0.5f * (x + z); z = x; d[p] = g * y; b[i] += vel * y; p = (p + 1) % (n + 2);
        }
    }
    Filter(b, [&](Biquad& q) { q.peak(SR, 240, 1.1, 3); }); Filter(b, [&](Biquad& q) { q.peak(SR, 2600, 0.8, 2.5); }); Filter(b, [&](Biquad& q) { q.highpass(SR, 70, 0.7); });
    Fade(b, 0, 0.05); return b;
}
// Big skin drum: falling fundamental, membrane modes, slap and a little wood
static Buf Drum(float f, float vel, double secs, float skin, uint32_t seed) {
    static const float R[7] = {1, 1.594f, 2.136f, 2.296f, 2.653f, 2.918f, 3.60f}, A[7] = {1, .52f, .34f, .20f, .16f, .12f, .08f}, D[7] = {.62f, .30f, .22f, .16f, .13f, .10f, .07f};
    Buf b = New(secs); Rng r(seed); const float ds = sqrtf(70 / f);
    for (int k = 0; k < 7; k++) {
        double ph = TAU * r.u() * (k ? 1 : 0); const float det = 1 + 0.012f * r.b() * (k > 0);
        for (size_t i = 0; i < b.size(); i++) {
            const float t = (float)i / SR, bend = 1 + 0.55f * vel * expf(-t / 0.028f) + 0.07f * expf(-t / 0.2f);
            ph += TAU * f * R[k] * det * bend / SR; b[i] += vel * A[k] * (float)sin(ph) * expf(-t / (D[k] * ds * (0.6f + 0.5f * vel))) * std::min(1.f, t / 0.0012f);
        }
    }
    Svf s1, s2; s1.set(std::min(1400.f, f * 7), 0.8f); s2.set(3200, 0.7f);
    for (size_t i = 0; i < b.size() && i < SR / 3; i++) { const float t = (float)i / SR, w = r.b(); s1.run(w); s2.run(w); b[i] += skin * vel * (0.9f * s1.bp * expf(-t / 0.028f) + 0.35f * vel * s2.bp * expf(-t / 0.007f)); }
    for (auto& x : b) x = tanhf(1.5f * x) / 1.5f;
    Fade(b, 0, 0.1); return b;
}
// Air rushing past: noise through moving bands, brightest and loudest at "peak"
static Buf Whoosh(double secs, double peak, float lo, float hi, float body, uint32_t seed) {
    Buf b = New(secs); Rng r(seed); Svf a, c, d; float fl = 0, fs = 0;
    for (size_t i = 0; i < b.size(); i++) {
        const float t = (float)(i / (double)SR), x = (float)((t - peak) / (t < peak ? peak * 0.42 : (secs - peak) * 0.33)), g = expf(-0.5f * x * x), shape = expf(-fabsf(x) * 0.9f);
        if (i % 16 == 0) { fl += 0.004f * (r.b() * 6 - fl); fs += 0.06f * (fl - fs); const float f = lo * powf(hi / lo, shape) * (1 + 0.10f * fs) * (1.f - 0.14f * Smooth((t - (float)peak) / 0.25f + 0.5f)); a.set(f, 1.6f); c.set(f * 2.3f, 2.2f); d.set(170 + 120 * g, 0.9f); }
        const float w = r.b(); a.run(w); c.run(w); d.run(w);
        b[i] = g * (a.bp + 0.45f * c.bp * g + body * d.lp * 1.4f) * (1 + 0.25f * fs);
    }
    Fade(b, 0.05, 0.1); return b;
}
// Sustained tone that repeats without a seam: every partial completes whole cycles in the loop
static Buf Drone(float f, double loop, uint32_t seed) {
    Buf b = New(loop); Rng r(seed); const double q = 1 / loop;
    for (int h = 1; h <= 16 && f * h < 9000; h++) {
        const float amp = powf((float)h, -1.25f) / (1 + powf(f * h / 2600.f, 3.f)) * (h == 1 ? 0.8f : 1);
        for (int k = -1; k <= 1; k++) {
            const double fk = round((f * h + k * (0.4 + 0.22 * h)) / q) * q, ph = TAU * r.u(), tr = q * (1 + (h + k + 4) % 4), tp = TAU * r.u();
            for (size_t i = 0; i < b.size(); i++) { const double t = (double)i / SR; b[i] += (float)(amp * sin(2 * kPi * fk * t + ph) * (1 + 0.28 * sin(2 * kPi * tr * t + tp))); }
        }
    }
    return b;
}

// ---- files -------------------------------------------------------------------------------------
static std::wstring g_stems, g_out; static size_t g_total = 0; static bool g_ok = true;
// One or two channels, 16 bit with triangular dither, peak at -1.5 dBFS. The gain used is printed: the
// score subtracts it to get back to the level of the original mix.
static void Save(const char* name, std::vector<Buf> ch, int rate = SR, bool keepLow = false) {
    float pk = 1e-9f; double e = 0;
    for (auto& b : ch) { if (!keepLow) Filter(b, [](Biquad& q) { q.highpass(SR, 24, 0.7); }); b = demo::Resample(b, SR, rate); for (float x : b) { pk = std::max(pk, fabsf(x)); e += (double)x * x; } }
    const float g = 0.84f / pk; const int C = (int)ch.size(); const size_t n = ch[0].size(); std::vector<int16_t> s(n * C); Rng r(99);
    for (size_t i = 0; i < n; i++) for (int c = 0; c < C; c++) s[i * C + c] = (int16_t)lrintf(std::max(-32767.f, std::min(32767.f, g * ch[c][i] * 32767.f + 0.5f * (r.b() + r.b()))));
    const uint32_t bytes = (uint32_t)(s.size() * 2); uint8_t h[44]; auto p32 = [&](int at, uint32_t v) { for (int i = 0; i < 4; i++) h[at + i] = (uint8_t)(v >> (8 * i)); };
    memcpy(h, "RIFF", 4); p32(4, 36 + bytes); memcpy(h + 8, "WAVEfmt ", 8); p32(16, 16); p32(20, 1 | C << 16); p32(24, rate); p32(28, rate * 2 * C); p32(32, (2 * C) | 16 << 16); memcpy(h + 36, "data", 4); p32(40, bytes);
    const std::string nm = name; FILE* f = _wfopen((g_out + L"\\" + std::wstring(nm.begin(), nm.end())).c_str(), L"wb");
    if (!f || fwrite(h, 1, 44, f) != 44 || fwrite(s.data(), 2, s.size(), f) != s.size()) { printf("cannot write %s\n", name); g_ok = false; }
    if (f) fclose(f);
    g_total += 44 + bytes;
    printf("%-18s %d ch %6.2f s %5d Hz %6.2f MB  rms %5.1f dBFS  gain used %+5.1f dB\n", name, C, (double)n / rate, rate, bytes / 1048576.0, 10 * log10(e / (n * C)) + 20 * log10(g), 20 * log10(g));
}
static const demo::Wav& Stem(const std::string& name) {
    static std::map<std::string, demo::Wav> all; auto it = all.find(name); if (it != all.end()) return it->second;
    demo::Wav w; std::vector<uint8_t> raw; std::string err; const std::string f = name + ".wav";
    if (!demo::ReadAll(g_stems + L"\\" + std::wstring(f.begin(), f.end()), 1u << 30, raw, err) || !demo::ParseWav(raw, w, err) || w.rate != SR || w.ch != 2) { printf("%s: %s\n", f.c_str(), err.empty() ? "must be 48 kHz stereo" : err.c_str()); exit(1); }
    return all.emplace(name, std::move(w)).first->second;
}
enum { STEREO, LEFT, MONO };
struct Part { const char* stem; float db; };
// from: seconds in the recording (a beat); the cut starts LEAD earlier. Fades keep the cuts free of clicks.
static std::vector<Buf> Cut(const std::vector<Part>& parts, double from, double beats, double in, double out, int mode) {
    const size_t a = (size_t)lround((from - LEAD) * SR), n = (size_t)((beats * BEAT + LEAD) * SR);
    std::vector<Buf> ch(mode == STEREO ? 2 : 1, Buf(n, 0.f));
    for (auto& p : parts) { const demo::Wav& w = Stem(p.stem); const float g = DbToLin(p.db); for (size_t i = 0; i < n && a + i < w.frames(); i++) { const float L = g * w.s[2 * (a + i)], R = g * w.s[2 * (a + i) + 1]; if (mode == STEREO) { ch[0][i] += L; ch[1][i] += R; } else ch[0][i] += mode == LEFT ? L : 0.70710678f * (L + R); } }
    for (auto& b : ch) Fade(b, in, out);
    return ch;
}
// Loop of whole beats: what follows the end is cross-faded into the start
static std::vector<Buf> Loop(const std::vector<Part>& parts, double from, int beats, double xf, int mode) {
    auto c = Cut(parts, from + LEAD, beats + xf / BEAT, 0, 0, mode); const size_t n = (size_t)lround(beats * BEAT * SR);
    for (auto& b : c) { for (size_t i = n; i < b.size(); i++) { const float a = Smooth((float)(i - n) / (b.size() - n)); b[i - n] = b[i] * sqrtf(1 - a) + b[i - n] * sqrtf(a); } b.resize(n); }
    return c;
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) { puts("make_demo_audio <stems folder> <output folder>"); return 2; }
    g_stems = argv[1]; g_out = argv[2];
    enum { Eb3 = 51, Eb4 = 63, Fs4 = 66, Bb4 = 70, Cs5 = 73, F5 = 77 };

    puts("-- opening: the piano figure. One channel only: its left and right partly cancel when added");
    Save("piano.wav", Cut({{"piano", 0}}, PIANO, 42, 0.002, 1.2, LEFT));

    puts("-- build-up, 16 beats, faded out just before the finale");
    const double L = 15.6, OUT = 0.75;
    Save("a-choir-low.wav", Cut({{"choir_male", 0}, {"choir_mix", 0}}, BUILD, L, 0.35, OUT, STEREO));
    Save("a-choir-high.wav", Cut({{"choir_female", 0}}, BUILD, 11, 0.02, 0.5, STEREO));
    Save("a-strings.wav", Cut({{"strings_01", 0}, {"spiccato_02", 3}, {"slow_sords", 0}}, BUILD, L, 0.35, OUT, STEREO));
    Save("a-horns.wav", Cut({{"french_horns", 0}}, BUILD, L, 0.35, OUT, STEREO));
    Save("a-bass.wav", Cut({{"contrabass", 0}}, BUILD, L, 0.05, OUT, MONO));
    Save("a-flute.wav", Cut({{"flute", 0}}, BUILD + 8 * BEAT, L - 8, 0.01, OUT, MONO));
    Save("a-bells.wav", Cut({{"bells", 0}, {"cymbals_short", 0}}, BUILD, 15.9, 0.005, 0.3, MONO));
    Save("a-roll.wav", Cut({{"timpani", 0}}, BUILD - 2.5 * BEAT, 2.4, 0.03, 0.12, MONO));

    puts("-- finale, 20 beats and the ring-out");
    const double F = 25; const double E = 0.8;
    Save("f-choir.wav", Cut({{"choir_female", 0}}, FINALE, F, 0.002, E, STEREO));
    Save("f-strings.wav", Cut({{"strings_01", 0}, {"tremolo_strings", 0}}, FINALE, F, 0.002, E, STEREO));
    Save("f-runs.wav", Cut({{"strings_fast_acc", 0}, {"spiccato", 0}}, FINALE, 18, 0.002, 0.4, STEREO));
    Save("f-horns.wav", Cut({{"french_horns", 0}}, FINALE, F, 0.002, E, STEREO));
    Save("f-harp.wav", Cut({{"harp", 0}}, FINALE, 12, 0.002, 0.4, STEREO));
    Save("f-bells.wav", Cut({{"bells", 0}}, FINALE, 26.5, 0.002, 1.2, MONO));
    Save("f-bass.wav", Cut({{"contrabass", 0}, {"piano", 0}}, FINALE, F, 0.002, E, MONO));
    Save("f-timpani.wav", Cut({{"timpani", 0}}, FINALE, F, 0.002, E, MONO));
    Save("f-anvil.wav", Cut({{"anvil_low", 0}}, FINALE, F, 0.002, E, STEREO));
    Save("f-cymbals.wav", Cut({{"cymbals_01", 0}, {"various_metals", 3}}, FINALE, 6, 0.002, 0.5, STEREO));
    {   // the finale's own first chord backwards: a breath in before it
        auto a = Cut({{"cymbals_01", 6}, {"choir_female", 0}, {"strings_01", 0}, {"french_horns", -3}}, FINALE, 3.2, 0.001, 0.05, STEREO);
        for (auto& b : a) { for (size_t i = 0; i < b.size(); i++) b[i] *= expf(-(float)i / SR / 0.55f); std::reverse(b.begin(), b.end()); Fade(b, 0.5, 0.02); }
        Save("inhale.wav", a);
    }

    puts("-- \"Your turn\": loops of 8 beats");
    Save("play-harp.wav", Loop({{"harp", 0}}, FINALE, 8, 0.03, LEFT), SR, true);
    Save("play-voices.wav", Loop({{"choir_female", 0}}, FINALE, 8, 0.6, LEFT), SR, true);
    Save("play-drums.wav", Loop({{"timpani", 0}, {"anvil_low", 0}}, FINALE, 8, 0.01, MONO), SR, true);

    puts("-- accents");
    {   // one note per speaker, together an E flat minor ninth
        const int note[5] = {Eb4 + 12, Fs4 + 12, Bb4 + 12, Cs5 + 12, F5 + 12}; const double each = 3.2; Buf b = New(5 * each);
        for (int i = 0; i < 5; i++) {
            Buf c = Bell(Hz(note[i]), 0.9f, each - 0.05, 0.85f, 40 + i);
            Add(c, Pluck(Hz(note[i] - 12), 0.8f, 2.6, 3.f, 50 + i), 0, 0.8f); Add(c, Bell(Hz(note[i] + 12), 0.22f, 1.6, 0.8f, 60 + i), BEAT / 2); Add(c, Bell(Hz(note[i] + 19), 0.10f, 1.4, 0.8f, 65 + i), BEAT);
            Fade(c, 0, 0.4); Add(b, c, i * each + LEAD);
        }
        Save("chimes.wav", {b});
        const char* fn[5] = {"hold-1.wav", "hold-2.wav", "hold-3.wav", "hold-4.wav", "hold-5.wav"}; const int low[5] = {Eb4, Fs4, Bb4, Cs5, F5};
        for (int i = 0; i < 5; i++) Save(fn[i], {Drone(Hz(low[i]), 4, 70 + i)}, 24000, true);
    }
    Save("whoosh-1.wav", {Whoosh(2.4, 1.25, 260, 2600, 0.5f, 700)}); Save("whoosh-2.wav", {Whoosh(3.0, 1.2, 180, 1900, 0.8f, 720)});
    Save("boom.wav", {Drum(46, 1.f, 2.8, 0.8f, 730)}, 24000);
    {   // subwoofer line, starts with the build-up: a swell, the bass notes an octave down, then the finale's accents
        Buf b = New(42 * BEAT);
        auto sub = [&](float f, double beat, double beats, float v, double att, float drop) {
            double ph = 0; const float len = (float)(beats * BEAT); const size_t n = (size_t)((len + 0.5f) * SR), p = (size_t)((beat * BEAT + LEAD) * SR);
            for (size_t i = 0; i < n && p + i < b.size(); i++) { const float t = (float)i / SR, e = Smooth(t / (float)att) * (t > len ? expf(-(t - len) / 0.10f) : 1.f); ph += TAU * f * (1 + drop * expf(-t / 0.05f)) / SR; b[p + i] += v * e * (float)(sin(ph) + 0.18 * sin(2 * ph) + 0.05 * sin(3 * ph)) * (drop > 0 ? 0.5f + 0.5f * expf(-t / 0.7f) : 1.f); }
        };
        const float eb = Hz(27), bn = Hz(35), fs = Hz(30), db = Hz(37);       // Eb1 38.9, B1 61.7, F#1 46.2, Db2 69.3 Hz: all within reach of small subwoofers
        sub(eb, 0, 1.75, 0.95f, 0.30, 0); sub(bn, 2, 1.75, 0.40f, 0.05, 0); sub(fs, 4, 1.75, 0.48f, 0.05, 0); sub(db, 6, 1.75, 0.42f, 0.05, 0);
        sub(eb, 8, 1.75, 0.55f, 0.05, 0); sub(bn, 10, 1.75, 0.46f, 0.05, 0); sub(bn, 12, 1.75, 0.50f, 0.05, 0); sub(db, 14, 1.0, 0.52f, 0.05, 0);
        sub(eb, 16, 3.0, 1.f, 0.010, 0.7f); for (double at : {19.0, 20.0, 23.0, 24.0, 27.0}) sub(eb, at, 0.9, at == 24 ? 0.85f : 0.62f, 0.010, 0.6f);
        sub(bn, 28, 1.8, 0.75f, 0.010, 0.5f); sub(db, 30, 1.8, 0.75f, 0.010, 0.5f); sub(eb, 32, 2.6, 0.95f, 0.010, 0.7f); sub(eb, 35, 0.9, 0.7f, 0.010, 0.6f); sub(eb, 36, 3.6, 1.f, 0.010, 0.8f);
        Fade(b, 0, 0.6); Save("sub.wav", {b}, 12000, true);
    }
    printf("total %.1f MB\n", g_total / 1048576.0);
    return g_ok ? 0 : 1;
}
