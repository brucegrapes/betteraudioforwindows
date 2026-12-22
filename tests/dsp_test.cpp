// Offline checks for the upmixer: channel steering, alignment, level safety, NaN-free output.
#include "../src/dsp.h"
#include <cstdio>
#include <random>
#include <functional>
#include <memory>
#include <utility>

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
            if (!Finite(v)) r.nan = true;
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

    // ------------------------------------------------------------------------------------------
    // Room compensation
    // ------------------------------------------------------------------------------------------
    {
        RoomLayout std_;
        RoomComp f = ComputeRoom(std_, false), fi = ComputeRoom(std_, true);
        float worst = 0;
        for (int c = 0; c < 6; c++) worst = std::max({worst, fabsf(f.delayMs[c]), fabsf(f.gainDb[c]), fabsf(fi.gainDb[c])});
        printf("Room: standard layout distances %.2f/%.2f/%.2f/%.2f/%.2f/%.2f m, angles FL %.0f C %.0f RL %.0f\n",
               f.dist[0], f.dist[1], f.dist[2], f.dist[3], f.dist[4], f.dist[5], f.angle[0], f.angle[2], f.angle[4]);
        Check(worst < 0.02f, "standard (ITU-R BS.775) layout needs no compensation");
        Check(fabsf(f.angle[0] + 30) < 0.5f && fabsf(f.angle[1] - 30) < 0.5f && fabsf(f.angle[4] + 110) < 0.5f, "standard layout angles are +-30 / +-110 degrees");

        RoomLayout r = std_; r.ly += 0.6f;   // seat moved 60 cm towards the back
        RoomComp g = ComputeRoom(r, false), gf = ComputeRoom(r, true);
        printf("Room: seat 0.6 m back -> dist FL %.2f RL %.2f m; delay FL %.2f RL %.2f ms; level FL %.1f RL %.1f dB; Fill RL %.1f dB\n",
               g.dist[0], g.dist[4], g.delayMs[0], g.delayMs[4], g.gainDb[0], g.gainDb[4], gf.gainDb[4]);
        float dmax = 0; for (int c = 0; c < 6; c++) dmax = std::max(dmax, g.dist[c]);
        bool okD = true; for (int c = 0; c < 6; c++) okD &= fabsf(g.delayMs[c] - (dmax - g.dist[c]) / 343.f * 1000.f) < 0.01f;
        Check(okD, "delays align every speaker to the farthest one (343 m/s)");
        Check(g.delayMs[4] > 1.5f && g.gainDb[4] < -2.f && g.gainDb[2] > -0.01f && g.delayMs[2] < 0.01f && g.gainDb[0] > -0.3f,
              "nearer rears are delayed and turned down; the farthest (centre) is untouched, fronts nearly so");
        Check(gf.delayMs[4] == 0 && gf.gainDb[4] < -2.f && gf.gainDb[0] == 0, "fill mode: no delays, rear level matched to the app's own fronts");
        Check(g.gainDb[3] == 0 && g.delayMs[3] >= 0, "subwoofer: delay only, level left to the user");

        RoomLayout back; bool parsed = back.FromCsv(r.ToCsv());
        Check(parsed && fabsf(back.ly - r.ly) < 0.01f && fabsf(back.sx[5] - r.sx[5]) < 0.01f && back.comp == r.comp, "layout survives the settings/API text round trip");
        RoomLayout bad; Check(!bad.FromCsv("1,2,3") && fabsf(bad.w - 4.5f) < 1e-6f, "malformed layout text is rejected and leaves the layout unchanged");
    }
    {   // the original (A/B) path: delay and level on the front channels
        Upmixer u; u.init(48000, 1024, false);
        float p[P_COUNT]; memcpy(p, FindPreset("cinema")->v, sizeof(p)); u.setParams(p, true);
        RoomComp rc = {}; rc.delayMs[0] = 2.0f; rc.gainDb[0] = -6.0206f; u.setRoom(rc);
        u.setBypass(true);
        std::vector<float> in(2 * 4096, 0.f), out(6 * 4096);
        for (int k = 0; k < 6; k++) u.process(in.data(), out.data(), 4096);
        in[2 * 100] = in[2 * 100 + 1] = 0.5f;
        u.process(in.data(), out.data(), 4096);
        int aL = -1, aR = -1; float bL = 0, bR = 0;
        for (int i = 0; i < 4096; i++) { if (fabsf(out[6 * i]) > bL) { bL = fabsf(out[6 * i]); aL = i; } if (fabsf(out[6 * i + 1]) > bR) { bR = fabsf(out[6 * i + 1]); aR = i; } }
        printf("Room A/B path: FL peak %.3f at %d, FR peak %.3f at %d (FL set to +2 ms, -6 dB)\n", bL, aL, bR, aR);
        Check(aL - aR == 96 && fabsf(bL / bR - 0.5f) < 0.01f, "front delay (96 samples) and level (-6 dB) applied exactly");
    }
    {   // the upmix path: centre delayed 1 ms and -6 dB against an uncompensated run
        auto burst = [](std::vector<float>& in) { for (int i = 0; i < 8192; i++) { float s = (i >= 3000 && i < 3048) ? 0.5f * (float)sin(2 * kPi * 1500 * (i - 3000) / 48000.0) : 0.f; in[2 * i] = in[2 * i + 1] = s; } };
        float p[P_COUNT]; memcpy(p, FindPreset("cinema")->v, sizeof(p)); p[P_SDELAY] = 0; p[P_SPACE] = 0; p[P_DIALOG] = 0; p[P_FOCUS] = 0;
        int at[2]; float pk[2];
        for (int run = 0; run < 2; run++) {
            Upmixer u; u.init(48000, 1024, false); u.setParams(p, true);
            if (run) { RoomComp rc = {}; rc.delayMs[2] = 1.0f; rc.gainDb[2] = -6.0206f; u.setRoom(rc); }
            std::vector<float> in(2 * 8192, 0.f), out(6 * 8192); burst(in);
            u.process(in.data(), out.data(), 8192);
            at[run] = -1; pk[run] = 0;
            for (int i = 0; i < 8192; i++) if (fabsf(out[6 * i + 2]) > pk[run]) { pk[run] = fabsf(out[6 * i + 2]); at[run] = i; }
        }
        printf("Room upmix path: centre peak %d -> %d samples, level ratio %.3f\n", at[0], at[1], pk[1] / pk[0]);
        Check(at[1] - at[0] == 48 && fabsf(pk[1] / pk[0] - 0.5f) < 0.02f, "centre delay (48 samples) and level (-6 dB) applied on the upmix path");
    }
    {   // moving a speaker while audio plays must not click
        Upmixer u; u.init(48000, 1024, false);
        float p[P_COUNT]; memcpy(p, FindPreset("cinema")->v, sizeof(p)); u.setParams(p, true);
        const int n = 480; std::vector<float> in(2 * n), out(6 * n);
        float prev = 0, maxStep = 0, peak = 0; long t = 0;
        for (int blk = 0; blk < 400; blk++) {
            if (blk == 200) { RoomComp rc = {}; rc.delayMs[2] = 3.1f; u.setRoom(rc); }   // centre jumps 149 samples
            for (int i = 0; i < n; i++, t++) in[2 * i] = in[2 * i + 1] = 0.3f * (float)sin(tw * 1000 * t);
            u.process(in.data(), out.data(), n);
            for (int i = 0; i < n; i++) {
                float v = out[6 * i + 2];
                if (blk > 100) { maxStep = std::max(maxStep, fabsf(v - prev)); peak = std::max(peak, fabsf(v)); }
                prev = v;
            }
        }
        printf("Room delay change on a 1 kHz tone: largest sample step %.4f (steady-state limit %.4f)\n", maxStep, peak * 2 * (float)kPi * 1000 / 48000);
        Check(maxStep < peak * 0.2f, "a delay change is crossfaded (no click)");
    }

    // ------------------------------------------------------------------------------------------
    // Natural bass: bass management like an AV receiver with small speakers
    // ------------------------------------------------------------------------------------------
    auto bassParams = [](float* p, bool small) {
        memcpy(p, FindPreset("cinema")->v, sizeof(float) * P_COUNT);
        p[P_CENTER] = -30; p[P_SURR] = -30; p[P_SPACE] = 0; p[P_WRAP] = 0; p[P_MATRIX] = 0; p[P_DIALOG] = 0; p[P_FOCUS] = 0;
        p[P_BASS] = 0; p[P_PUNCH] = 0; p[P_SUBLOW] = 15; p[P_XOVER] = 80; p[P_LFE] = 0; p[P_MASTER] = 0; p[P_REDIRECT] = small ? 1.f : 0.f;
    };
    // co-located acoustic sum FL + FR + LFE for a centred (mono) tone, relative to two full-range fronts
    auto bassSum = [&](bool small, float f, float* corrFL = nullptr, int pol = 0) {
        Upmixer u; u.init(48000, 1024, false);
        float p[P_COUNT]; bassParams(p, small); p[P_SUBPOL] = (float)pol; u.setParams(p, true);
        const int n = 48000; std::vector<float> in(2 * n), out(6 * n);
        for (int i = 0; i < n; i++) in[2 * i] = in[2 * i + 1] = 0.2f * (float)sin(2 * kPi * f * i / 48000.0);
        u.process(in.data(), out.data(), n);
        double s = 0, ref = 0, xy = 0, xx = 0, yy = 0;
        for (int i = n / 2; i < n; i++) {
            double fl = out[6 * i], fr = out[6 * i + 1], lf = out[6 * i + 3];
            s += (fl + fr + lf) * (fl + fr + lf); ref += 0.4 * 0.4 * 0.5;
            xy += fl * lf; xx += fl * fl; yy += lf * lf;
        }
        if (corrFL) *corrFL = (float)(xy / sqrt(xx * yy + 1e-30));
        return 10 * log10(s / ref);
    };
    {
        float worstSmall = 0, worstLarge = 0;
        printf("Bass sum FL+FR+LFE (dB re two full-range fronts):\n   Hz     small   large\n");
        for (float f : {35.f, 50.f, 65.f, 80.f, 100.f, 130.f, 180.f, 250.f}) {
            float a = (float)bassSum(true, f), b = (float)bassSum(false, f);
            printf("  %4.0f  %+6.2f  %+6.2f\n", f, a, b);
            worstSmall = std::max(worstSmall, fabsf(a)); worstLarge = std::max(worstLarge, fabsf(b));
        }
        Check(worstSmall < 1.0f, "small fronts: bass sums flat (within 1 dB) through the crossover, nothing doubled");
        Check(worstLarge > 2.0f, "large fronts (copy to the subwoofer) is the uneven case, as expected");
        float c80 = 0, c80inv = 0;
        bassSum(true, 80.f, &c80); bassSum(true, 80.f, &c80inv, 1);
        printf("Front/sub correlation at the 80 Hz crossover: %.2f (inverted sub %.2f)\n", c80, c80inv);
        Check(c80 > 0.9f, "fronts and subwoofer are in phase at the crossover");
        Check(c80inv < -0.9f, "Invert subwoofer flips its polarity");
    }
    {   // subwoofer time alignment: + delays the sub, - delays the other speakers
        auto peaks = [&](float align, int& atFL, int& atLFE) {
            Upmixer u; u.init(48000, 1024, false);
            float p[P_COUNT]; bassParams(p, true); p[P_SUBALIGN] = align; u.setParams(p, true);
            std::vector<float> in(2 * 8192, 0.f), out(6 * 8192);
            for (int i = 0; i < 8192; i++) in[2 * i] = in[2 * i + 1] = (i >= 3000 && i < 3048) ? 0.4f * (float)sin(2 * kPi * 60 * (i - 3000) / 48000.0) : 0.f;
            u.process(in.data(), out.data(), 8192);
            float bF = 0, bL = 0; atFL = atLFE = -1;
            for (int i = 0; i < 8192; i++) { if (fabsf(out[6 * i]) > bF) { bF = fabsf(out[6 * i]); atFL = i; } if (fabsf(out[6 * i + 3]) > bL) { bL = fabsf(out[6 * i + 3]); atLFE = i; } }
        };
        int f0, l0, f1, l1, f2, l2;
        peaks(0, f0, l0); peaks(2, f1, l1); peaks(-2, f2, l2);
        printf("Sub alignment: 0 ms FL %d LFE %d; +2 ms FL %d LFE %d; -2 ms FL %d LFE %d\n", f0, l0, f1, l1, f2, l2);
        Check(l1 - l0 == 96 && f1 == f0 && f2 - f0 == 96 && l2 == l0, "subwoofer time alignment moves the sub by exactly 2 ms either way");
    }
    {   // subwoofer low limit
        auto sub25 = [&](float lim) {
            Upmixer u; u.init(48000, 1024, false);
            float p[P_COUNT]; bassParams(p, true); p[P_SUBLOW] = lim; u.setParams(p, true);
            const int n = 48000; std::vector<float> in(2 * n), out(6 * n);
            for (int i = 0; i < n; i++) in[2 * i] = in[2 * i + 1] = 0.2f * (float)sin(2 * kPi * 22 * i / 48000.0);
            u.process(in.data(), out.data(), n);
            double e = 0; for (int i = n / 2; i < n; i++) e += out[6 * i + 3] * out[6 * i + 3];
            return 10 * log10(e / (n / 2) + 1e-30);
        };
        double a = sub25(15), b = sub25(40);
        printf("22 Hz rumble on the subwoofer: low limit 15 Hz %.1f dB, 40 Hz %.1f dB\n", a, b);
        Check(a - b > 12, "subwoofer low limit removes rumble below it (24 dB/octave)");
    }
    {   // Fill mode: the subwoofer skips the STFT delay (same filters as Full mode, minus N samples)
        auto lfePeak = [](bool fill) {
            Upmixer u; u.init(48000, fill ? 512 : 1024, fill);
            float p[P_COUNT]; memcpy(p, FindPreset("cinema")->v, sizeof(p)); p[P_SUBLOW] = 15; u.setParams(p, true);
            std::vector<float> in(2 * 4096, 0.f), out(6 * 4096);
            for (int k = 0; k < 2; k++) u.process(in.data(), out.data(), 4096);
            in[2 * 100] = in[2 * 100 + 1] = 0.5f;
            u.process(in.data(), out.data(), 4096);
            int at = -1; float best = 0;
            for (int i = 0; i < 4096; i++) if (fabsf(out[6 * i + 3]) > best) { best = fabsf(out[6 * i + 3]); at = i; }
            return std::make_pair(at - 100 - u.lookahead(), u.latency() - u.lookahead());
        };
        auto fi = lfePeak(true), fu = lfePeak(false);
        printf("Subwoofer impulse peak after the input: Fill %d samples, Full %d samples (STFT delay %d)\n", fi.first, fu.first, fu.second);
        Check(abs(fi.first - (fu.first - fu.second)) <= 2, "Fill mode: the subwoofer is not held back by the STFT delay");
    }

    // ------------------------------------------------------------------------------------------
    // Limiter, bass boost, drift correction, 7.1
    // ------------------------------------------------------------------------------------------
    {   // hot 40 Hz bass, 5 dB into the subwoofer limiter, must stay a clean sine
        Upmixer u; u.init(48000, 1024, false);
        float p[P_COUNT]; bassParams(p, true); u.setParams(p, true);
        const int n = 96000; std::vector<float> in(2 * n), out(6 * n);
        for (int i = 0; i < n; i++) in[2 * i] = in[2 * i + 1] = 0.9f * (float)sin(tw * 40 * i);
        u.process(in.data(), out.data(), n);
        double fund = 0, harm = 0; float pk = 0;
        for (int h = 1; h <= 9; h++) {
            double re = 0, im = 0;
            for (int i = n / 2; i < n; i++) { re += out[6 * i + 3] * cos(tw * 40 * h * i); im += out[6 * i + 3] * sin(tw * 40 * h * i); }
            (h == 1 ? fund : harm) += re * re + im * im;
        }
        for (int i = 0; i < n; i++) pk = std::max(pk, fabsf(out[6 * i + 3]));
        double thd = 100 * sqrt(harm / fund);
        printf("Limited 40 Hz bass: distortion %.3f %%, peak %.3f\n", thd, pk);
        Check(thd < 0.5 && pk <= 0.9445f, "loud bass is limited without distortion or overshoot");
    }
    {   // look-ahead: a sudden full-scale burst never exceeds the ceiling
        PeakLimiter l; l.init(48000, 144, 5, 120, 0.944f); Delay d; d.init(200); float worst = 0; std::uniform_real_distribution<float> ud(-3.f, 3.f);
        for (int i = 0; i < 200000; i++) { float x = (i / 3000) % 2 ? ud(rng) : 0.1f * ud(rng); d.push(x); worst = std::max(worst, fabsf(d.tap(l.delay()) * l.next(fabsf(x)))); }
        printf("Limiter worst peak on +9.5 dB bursts: %.4f\n", worst);
        Check(worst <= 0.9445f, "limiter never overshoots");
    }
    {   // Bass Boost: fronts + subwoofer add up to the shelf itself, no step at the crossover
        float worst = 0;
        for (float f : {40.f, 80.f, 105.f, 120.f, 150.f, 200.f, 300.f}) {
            Upmixer u; u.init(48000, 1024, false); float p[P_COUNT]; bassParams(p, true);
            p[P_XOVER] = 120; p[P_BASS] = 6; p[P_BASSF] = 105; u.setParams(p, true);
            Biquad ref; ref.lowshelf(48000, 105, 6);
            const int n = 48000; std::vector<float> in(2 * n), out(6 * n); double s = 0, r = 0;
            for (int i = 0; i < n; i++) in[2 * i] = in[2 * i + 1] = 0.05f * (float)sin(tw * f * i);
            u.process(in.data(), out.data(), n);
            for (int i = 0; i < n; i++) { double y = 2 * ref.process(in[2 * i]), v = out[6 * i] + out[6 * i + 1] + out[6 * i + 3]; if (i >= n / 2) { s += v * v; r += y * y; } }
            worst = std::max(worst, (float)fabs(10 * log10(s / r)));
        }
        printf("Bass Boost: worst deviation from the +6 dB shelf %.2f dB\n", worst);
        Check(worst < 1.f, "bass boost is smooth through the crossover");
    }
    for (double ppm : {300.0, -300.0}) {   // 5 minutes with a capture clock that runs fast / slow
        DriftResampler rs; rs.init(9600); DriftControl dc; dc.reset();
        double fifo = 1200, arrive = 0; int minF = 1 << 30, maxF = 0; double err = 0, sig = 0; long rd = 0;
        std::vector<float> out(480 * 6); double w = 2 * kPi * 1000 / 48000, cc = 0, ss = 0, yy = 0; int m = 0;
        for (int b = 0; b < 30000; b++) {
            arrive += 480 * (1 + ppm * 1e-6); if (arrive >= 480) { int k = (int)(arrive / 480) * 480; fifo += k; arrive -= k; }
            int need = rs.needed(480, dc.ratio()); float* t = rs.tail();
            for (int i = 0; i < need; i++, rd++) for (int c = 0; c < 6; c++) t[6 * i + c] = 0.5f * (float)sin(w * rd);
            fifo -= need; rs.commit(need); rs.produce(out.data(), 480, dc.ratio()); dc.update((int)fifo, 480);
            if (b > 1000) { minF = std::min(minF, (int)fifo); maxF = std::max(maxF, (int)fifo); }
            if (b == 29000) { // residual after removing the best-fit sine of the block
                double wr = w * dc.ratio(), a11 = 0, a12 = 0, a22 = 0;
                for (int i = 0; i < 480; i++) { double c = cos(wr * i), s = sin(wr * i), y = out[6 * i]; a11 += c * c; a12 += c * s; a22 += s * s; cc += y * c; ss += y * s; yy += y * y; m++; }
                double det = a11 * a22 - a12 * a12, A = (cc * a22 - ss * a12) / det, B = (ss * a11 - cc * a12) / det;
                for (int i = 0; i < 480; i++) { double e = out[6 * i] - A * cos(wr * i) - B * sin(wr * i); err += e * e; } sig = yy;
            }
        }
        double snr = 10 * log10(sig / (err + 1e-30));
        printf("Drift %+.0f ppm, 5 min: buffer margin %d..%d frames, ratio %.6f, tone purity %.0f dB\n", ppm, minF, maxF, dc.ratio(), snr);
        Check(minF > 100 && maxF < 1500, "clock drift is absorbed: no underrun, no overrun");
        Check(snr > 80, "drift correction is transparent");
    }
    {
        DriftResampler rs; rs.init(960); std::vector<float> o(6 * 480); bool exact = true; long rd = 0, wr = 0;
        auto sig = [](long i) { return i < 0 ? 0.f : (float)((i * 7919) % 2001 - 1000) / 1000.f; };
        for (int b = 0; b < 20; b++) { int need = rs.needed(480, 1.0); for (int i = 0; i < need; i++, rd++) for (int c = 0; c < 6; c++) rs.tail()[6 * i + c] = sig(rd);
            rs.commit(need); rs.produce(o.data(), 480, 1.0); for (int i = 0; i < 480; i++, wr++) exact &= fabsf(o[6 * i] - sig(wr)) < 1e-5f; }
        Check(exact, "without drift the resampler passes audio through unchanged");
    }
    {
        SurroundExpander x; x.init(48000); std::vector<float> a(6 * 48000), b(8 * 48000); double e6 = 0, e8 = 0;
        for (auto& v : a) v = nd(rng);
        x.process(a.data(), b.data(), 48000);
        for (int i = 480; i < 48000; i++) { for (int c = 4; c < 6; c++) e6 += a[6 * i + c] * a[6 * i + c]; for (int c = 4; c < 8; c++) e8 += b[8 * i + c] * b[8 * i + c]; }
        bool same = true; for (int i = 0; i < 48000; i++) for (int c = 0; c < 4; c++) same &= a[6 * i + c] == b[8 * i + c];
        Check(same && fabs(10 * log10(e8 / e6)) < 0.1, "7.1: fronts, centre and sub untouched, surround power unchanged across four speakers");
    }
    { float nan; uint32_t q = 0x7fc00000u; memcpy(&nan, &q, 4); Check(!Finite(nan) && ClampParam(P_XOVER, nan) == 80.f, "a NaN setting falls back to its default"); }

    printf("\n%s (%d failure%s)\n", failures ? "SOME CHECKS FAILED" : "ALL CHECKS PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
