// Offline checks for the upmixer: channel steering, alignment, level safety, NaN-free output.
#include "../src/dsp.h"
#include <cstdio>
#include <random>
#include <functional>
#include <memory>

using namespace dsp;
static const char* kCh[6] = {"FL", "FR", "C", "LFE", "RL", "RR"};
static int failures = 0;

struct Result { double rms[6]; float peak; bool nan; };

static Result Run(bool fill, const char* preset, std::function<void(int, float&, float&)> gen, int secs = 3, const float* overrideParams = nullptr) {
    Upmixer u; u.init(48000, fill ? 512 : 1024, fill);
    float p[P_COUNT]; memcpy(p, FindPreset(preset)->v, sizeof(p));
    if (overrideParams) memcpy(p, overrideParams, sizeof(p));
    u.setParams(p, true);
    const int n = 480, total = 48000 * secs, skip = 48000; // ignore first second (settling)
    std::vector<float> in(n * 2), out(n * 6);
    double acc[6] = {}; long cnt = 0; Result r = {}; r.peak = 0; r.nan = false;
    for (int t = 0; t < total; t += n) {
        for (int i = 0; i < n; i++) gen(t + i, in[2 * i], in[2 * i + 1]);
        u.process(in.data(), out.data(), n);
        for (int i = 0; i < n; i++) for (int c = 0; c < 6; c++) {
            float v = out[6 * i + c];
            if (!std::isfinite(v)) r.nan = true;
            r.peak = std::max(r.peak, fabsf(v));
            if (t + i >= skip) acc[c] += (double)v * v;
        }
        if (t >= skip) cnt += n;
    }
    for (int c = 0; c < 6; c++) r.rms[c] = cnt ? 10 * log10(acc[c] / cnt + 1e-20) : -200;
    return r;
}

static void Print(const char* name, const Result& r) {
    printf("%-34s", name);
    for (int c = 0; c < 6; c++) printf(" %s=%6.1f", kCh[c], r.rms[c]);
    printf("  peak=%.3f%s\n", r.peak, r.nan ? "  NaN!" : "");
}

static void Check(bool ok, const char* what) { if (!ok) { failures++; printf("   FAIL: %s\n", what); } else printf("   ok:   %s\n", what); }

int main() {
    const double tw = 2 * kPi / 48000;
    std::mt19937 rng(7); std::normal_distribution<float> nd(0.f, 0.15f);

    auto centre = [&](int i, float& l, float& r) { l = r = 0.3f * (float)sin(tw * 1000 * i); };
    auto left = [&](int i, float& l, float& r) { l = 0.3f * (float)sin(tw * 1000 * i); r = 0; };
    auto diffuse = [&](int, float& l, float& r) { l = nd(rng); r = nd(rng); };
    auto anti = [&](int i, float& l, float& r) { l = 0.3f * (float)sin(tw * 700 * i); r = -l; };
    auto bass = [&](int i, float& l, float& r) { l = r = 0.3f * (float)sin(tw * 50 * i); };
    auto loud = [&](int i, float& l, float& r) { l = r = 0.99f * (float)sin(tw * 60 * i) + nd(rng); };

    Result a = Run(false, "cinema", centre); Print("Full/Cinema  centred 1 kHz", a);
    Check(a.rms[2] > a.rms[0] + 15, "centred voice goes to the centre, fronts at least 15 dB lower");
    Check(a.rms[4] < a.rms[2] - 20, "centred voice does not leak into the rears (>20 dB down)");

    Result b = Run(false, "cinema", left); Print("Full/Cinema  hard-left 1 kHz", b);
    Check(b.rms[0] > b.rms[2] + 20, "hard-left stays in FL (centre >20 dB lower)");
    Check(b.rms[1] < -100, "hard-left does not appear in FR");
    Check(b.rms[4] < b.rms[0] - 20, "hard-left is not mistaken for ambience (RL >20 dB below FL)");

    Result c = Run(false, "cinema", diffuse); Print("Full/Cinema  diffuse noise", c);
    Check(c.rms[4] > c.rms[2] + 6, "uncorrelated ambience goes to the rears more than the centre");

    Result d = Run(false, "cinema", anti); Print("Full/Cinema  anti-phase 700 Hz", d);
    Check(d.rms[4] > d.rms[0] - 3, "matrix (out-of-phase) content is steered to the rears");
    Check(d.rms[2] < -60, "out-of-phase content never reaches the centre");

    Result e = Run(false, "bass", bass); Print("Full/Bass    50 Hz", e);
    Check(e.rms[3] > e.rms[0] + 20, "bass redirect: 50 Hz goes to the LFE, satellites >20 dB lower");

    Result e2 = Run(false, "cinema", bass); Print("Full/Cinema  50 Hz", e2);
    Check(e2.rms[3] > -30, "cinema: 50 Hz present on the LFE");

    Result f = Run(true, "cinema", centre); Print("Fill/Cinema  centred 1 kHz", f);
    Check(f.rms[0] < -150 && f.rms[1] < -150, "fill mode leaves FL/FR silent (the app plays them)");

    Result g = Run(true, "hall", diffuse); Print("Fill/Hall    diffuse noise", g);
    Check(g.rms[4] > -40, "fill mode produces rear ambience");

    // Echo guards. Everything Fill mode adds arrives 50-70 ms after the app's own fronts, so it
    // must carry no voice; and room reflections must never be built from dialogue.
    for (const char* pid : {"cinema", "hall", "music", "dialogue", "bass", "night"}) {
        Result v = Run(true, pid, centre);
        char nm[64]; snprintf(nm, sizeof nm, "Fill/%-8s centred 1 kHz", pid); Print(nm, v);
        Check(v.rms[2] < -150, "fill: no centre output (a late copy of a voice echoes)");
        Check(v.rms[4] < -60 && v.rms[5] < -60, "fill: centred voice stays out of the rears (>46 dB down)");
    }
    {
        float hp[P_COUNT]; memcpy(hp, FindPreset("hall")->v, sizeof hp); hp[P_WRAP] = 0;
        Result hv = Run(false, "hall", centre, 3, hp); Print("Full/Hall    centred 1 kHz, no wrap", hv);
        Check(hv.rms[4] < hv.rms[2] - 30, "hall reflections carry no dialogue (rears >30 dB below centre)");
    }
    auto mixGen = [&](unsigned seed, bool voice) {
        auto r = std::make_shared<std::mt19937>(seed);
        auto nd2 = std::make_shared<std::normal_distribution<float>>(0.f, 0.05f);
        return std::function<void(int, float&, float&)>([=](int i, float& l, float& rr) {
            float v = voice ? 0.3f * (float)sin(tw * 1000 * i) : 0.f;
            l = v + (*nd2)(*r); rr = v + (*nd2)(*r);
        });
    };
    for (bool fillMode : {true, false}) {
        Result mv = Run(fillMode, "cinema", mixGen(11, true)), mn = Run(fillMode, "cinema", mixGen(11, false));
        Print(fillMode ? "Fill/Cinema  voice + ambience" : "Full/Cinema  voice + ambience", mv);
        Print(fillMode ? "Fill/Cinema  ambience only" : "Full/Cinema  ambience only", mn);
        Check(mv.rms[4] < mn.rms[4] + 1.0 && mv.rms[5] < mn.rms[5] + 1.0, "a voice mixed with wide ambience adds <1 dB to the rears");
    }

    Result h = Run(false, "bass", loud); Print("Full/Bass    near-clipping input", h);
    Check(h.peak <= 1.0f && !h.nan, "limiter keeps output within full scale, no NaN");

    for (int i = 0; i < kPresetCount; i++) {
        Result r = Run(false, kPresets[i].id, loud, 2);
        char nm[64]; snprintf(nm, sizeof nm, "Full/%-8s loud mix", kPresets[i].id); Print(nm, r);
        Check(r.peak <= 1.0f && !r.nan, "preset is clip-safe and finite");
    }

    // Alignment: an impulse on both channels must appear at the same sample on every output.
    {
        Upmixer u; u.init(48000, 1024, false);
        float p[P_COUNT]; memcpy(p, FindPreset("cinema")->v, sizeof(p)); p[P_SDELAY] = 0; p[P_SPACE] = 0; p[P_SHICUT] = 20; p[P_BASS] = 0; p[P_PUNCH] = 0; p[P_DIALOG] = 0; p[P_XOVER] = 200;
        u.setParams(p, true);
        u.setBypass(true);
        std::vector<float> in(2 * 4096, 0.f), out(6 * 4096);
        for (int k = 0; k < 4; k++) u.process(in.data(), out.data(), 4096); // let bypass ramp settle
        in[2 * 100] = in[2 * 100 + 1] = 0.5f;
        u.process(in.data(), out.data(), 4096);
        int at = -1; float best = 0;
        for (int i = 0; i < 4096; i++) if (fabsf(out[6 * i]) > best) { best = fabsf(out[6 * i]); at = i; }
        printf("Bypass passthrough impulse peak at sample %d (input 100) -> latency %d samples, reported %d\n", at, at - 100, u.latency());
        Check(at - 100 == u.latency(), "reported latency matches the measured passthrough delay");
    }
    {
        Upmixer u; u.init(48000, 1024, false);
        float p[P_COUNT]; memcpy(p, FindPreset("cinema")->v, sizeof(p)); p[P_SDELAY] = 0; p[P_SPACE] = 0; p[P_DIALOG] = 0; p[P_FOCUS] = 0;
        u.setParams(p, true);
        std::vector<float> in(2 * 8192, 0.f), out(6 * 8192);
        for (int i = 0; i < 8192; i++) { float s = (i >= 3000 && i < 3048) ? 0.5f * (float)sin(2 * kPi * 1500 * (i - 3000) / 48000.0) : 0.f; in[2 * i] = in[2 * i + 1] = s; }
        u.process(in.data(), out.data(), 8192);
        int at = -1; float best = 0;
        for (int i = 0; i < 8192; i++) if (fabsf(out[6 * i + 2]) > best) { best = fabsf(out[6 * i + 2]); at = i; }
        printf("Centre burst (input 3000..3048) peak at %d -> centre delay ~%d samples\n", at, at - 3024);
        Check(abs(at - 3024 - u.latency()) < 48, "centre output is time-aligned with the fronts/LFE path");
    }

    printf("\n%s (%d failure%s)\n", failures ? "SOME CHECKS FAILED" : "ALL CHECKS PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
