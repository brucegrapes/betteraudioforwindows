// Offline checks for the upmixer: channel steering, alignment, level safety, NaN-free output.
#include "../src/dsp.h"
#include "../src/demo.h"
#include <cstdio>
#include <random>
#include <functional>
#include <memory>
#include <utility>

using namespace dsp;
static bool gCount = false; static long gAllocs = 0;       // memory requests while gCount is on
void* operator new(size_t n) { if (gCount) gAllocs++; if (void* p = malloc(n ? n : 1)) return p; throw std::bad_alloc(); }
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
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

// ---- surround demo --------------------------------------------------------------------------------
static std::vector<uint8_t> MakeWav(int tag, int ch, int rate, int bits, const std::vector<uint8_t>& data, long claim = -1) {
    std::vector<uint8_t> d; auto p16 = [&](uint32_t v) { d.push_back((uint8_t)v); d.push_back((uint8_t)(v >> 8)); }; auto p32 = [&](uint32_t v) { p16(v & 0xffff); p16(v >> 16); }; auto id = [&](const char* s) { d.insert(d.end(), s, s + 4); };
    id("RIFF"); p32((uint32_t)(36 + data.size())); id("WAVE"); id("fmt "); p32(16); p16(tag); p16(ch); p32(rate); p32(rate * ch * bits / 8); p16(ch * bits / 8); p16(bits); id("data"); p32(claim >= 0 ? (uint32_t)claim : (uint32_t)data.size());
    d.insert(d.end(), data.begin(), data.end()); return d;
}
// MD5 as in every FLAC file: of the samples that went in, so the decoder can be checked without the originals
static std::vector<uint8_t> Md5(std::vector<uint8_t> d) {
    static const int R[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}}; uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476}, K[64]; for (int i = 0; i < 64; i++) K[i] = (uint32_t)(int64_t)floor(fabs(sin(i + 1.0)) * 4294967296.0);
    const uint64_t bits = (uint64_t)d.size() * 8; d.push_back(0x80); while (d.size() % 64 != 56) d.push_back(0); for (int i = 0; i < 8; i++) d.push_back((uint8_t)(bits >> (8 * i)));
    for (size_t p = 0; p < d.size(); p += 64) {
        uint32_t m[16], a = h[0], b = h[1], c = h[2], e = h[3]; memcpy(m, &d[p], 64);
        for (int i = 0; i < 64; i++) { const int q = i / 16; uint32_t f = q == 0 ? (b & c) | (~b & e) : q == 1 ? (e & b) | (~e & c) : q == 2 ? b ^ c ^ e : c ^ (b | ~e); f += a + K[i] + m[(q == 0 ? i : q == 1 ? 5 * i + 1 : q == 2 ? 3 * i + 5 : 7 * i) % 16]; a = e; e = c; c = b; b += _rotl(f, R[q][i % 4]); }
        h[0] += a; h[1] += b; h[2] += c; h[3] += e;
    }
    std::vector<uint8_t> o(16); memcpy(&o[0], h, 16); return o;
}
static std::vector<uint8_t> Pcm16(const demo::Wav& w) { std::vector<uint8_t> o; o.reserve(w.s.size() * 2); for (float v : w.s) { const int x = (int)lrintf(v * 32768); o.push_back((uint8_t)x); o.push_back((uint8_t)(x >> 8)); } return o; }
// a show from score text, every sound being the same given clip
static std::shared_ptr<demo::Show> MakeShow(const std::string& text, std::vector<float> clip) {
    auto s = std::make_shared<demo::Show>(); std::string err; s->rate = 48000;
    if (!demo::ParseScore("score 1\n" + text, s->score, err)) { printf("score: %s\n", err.c_str()); exit(1); }
    auto& c = s->clips[{"x.wav", 0}]; c = std::move(clip);
    for (auto* l : {&s->score.objects, &s->score.free}) for (auto& o : *l) { o.clip = &c; if (o.length <= 0) o.length = o.loop ? s->score.length : c.size() / 48000.0; }
    return s;
}
static std::vector<float> Play(demo::Player& p, double secs, int block = 480) { std::vector<float> o, b(6 * block); for (int n = (int)(secs * 48000 / block); n > 0 && !p.finished(); n--) { p.render(b.data(), block); o.insert(o.end(), b.begin(), b.end()); } return o; }
static double Db(const std::vector<float>& o, int c, double a, double b) { double e = 0; size_t i0 = (size_t)(a * 48000), i1 = std::min(o.size() / 6, (size_t)(b * 48000)); for (size_t i = i0; i < i1; i++) e += (double)o[6 * i + c] * o[6 * i + c]; return 10 * log10(e / std::max<size_t>(1, i1 - i0) + 1e-20); }
// loudest sample above 5 kHz: clicks and zipper noise show up there, a low tone does not
static float Clicks(const std::vector<float>& o, double from) { float pk = 0; for (int c = 0; c < 6; c++) { LR4 a, b; a.highpass(48000, 5000); b.highpass(48000, 5000); for (size_t i = 0; i < o.size() / 6; i++) { const float v = b.process(a.process(o[6 * i + c])); if (i > from * 48000) pk = std::max(pk, fabsf(v)); } } return pk; }

static void DemoChecks() {
    printf("\n-- surround demo --\n");
    std::mt19937 rng(5); std::vector<RoomLayout> rooms(1);
    { RoomLayout r; r.w = 6; r.d = 5; r.lx = 1; r.ly = 1; for (int i = 0; i < 6; i++) { r.sx[i] = 1.5f + 0.7f * i; r.sy[i] = 4.5f; } rooms.push_back(r); }                 // everything on one side
    { RoomLayout r; r.sx[2] = r.sx[0]; r.sy[2] = r.sy[0]; r.sx[4] = r.sx[5] = r.lx; r.sy[4] = r.sy[5] = 3.9f; rooms.push_back(r); }                                          // speakers sharing a direction
    for (int k = 0; k < 40; k++) { RoomLayout r; std::uniform_real_distribution<float> u(0.1f, 3.9f); r.lx = u(rng); r.ly = u(rng); for (int i = 0; i < 6; i++) { r.sx[i] = u(rng); r.sy[i] = u(rng); } rooms.push_back(r); }
    {
        double worst = 0, step = 0; bool finite = true;
        for (auto& r : rooms) {
            demo::Panner p; p.set(ComputeRoom(r, false).angle);
            for (float sp : {0.f, 5.f, 40.f, 120.f, 360.f}) for (float d : {1.f, 0.6f, 0.f, -0.3f, -1.f, 2.f}) { float last[5] = {}; for (int a = -7300; a <= 7300; a += (d == 1 ? 1 : 7)) { float g[5]; p.gains(a * 0.1f, d, sp, g); double e = 0; for (int c = 0; c < 5; c++) { e += g[c] * g[c]; finite &= Finite(g[c]) && g[c] >= 0; if (a > -7300 && d == 1) step = std::max(step, (double)fabsf(g[c] * g[c] - last[c] * last[c])); last[c] = g[c]; } worst = std::max(worst, fabs(e - 1)); } }
        }
        printf("panner, %zu rooms: power error up to %.1e, power moves at most %.3f per 0.1 degree\n", rooms.size(), worst, step);
        Check(finite && worst < 1e-4, "panner keeps constant power at every angle, spread and distance, also in odd rooms");
        Check(step < 0.06, "gains change without jumps while a sound turns, also where speakers share a direction");
        demo::Panner p; p.set(ComputeRoom(rooms[0], false).angle); bool own = true; const float at[5] = {-30, 30, 0, -110, 110}; for (int c = 0; c < 5; c++) { float g[5]; p.gains(at[c], 1, 4, g); own &= g[c] * g[c] > 0.98f; }
        Check(own, "a sound placed on a speaker comes from that speaker");
    }
    {
        std::vector<float> sine(48000 * 4); for (size_t i = 0; i < sine.size(); i++) sine[i] = 0.5f * (float)sin(2 * kPi * 150 * i / 48000);
        auto s = MakeShow("length 4\nreverb 2 off 5000\nobject a\nfile x.wav\nplay 0\nat 0 0 1 10\nat 2.4 7200 1 10\n", sine);       // more than 8 turns a second
        demo::Player p(s, rooms[0], 20, false); auto o = Play(p, 5); double e = 0; for (int c = 0; c < 6; c++) e += pow(10, Db(o, c, 0.5, 2) / 10); const float fast = Clicks(o, 0.1);
        printf("racing sound: power %.2f dB, above 5 kHz %.0f dBFS\n", 10 * log10(e), 20 * log10(fast + 1e-9));
        Check(fabs(10 * log10(e) + 9.03) < 0.5 && fast < 0.0005f, "a sound racing around the room keeps its level and makes no zipper noise");
        s = MakeShow("length 4\nreverb 2 off 5000\nobject a\nfile x.wav\nplay 0\nlfe 0\nat 0 -110 1 10\njump 1 30 1 10\njump 2 0 0 0\njump 2.001 170 -1 0 gain=-20\n", sine); demo::Player j(s, rooms[0], 20, false); o = Play(j, 5);
        printf("jumps: above 5 kHz %.0f dBFS\n", 20 * log10(Clicks(o, 0.1) + 1e-9)); Check(Clicks(o, 0.1) < 0.002f, "a sound jumping to another speaker does not click");
        demo::Player q(s, rooms[0], 20, false); auto a = Play(q, 0.7); q.stop(); auto b = Play(q, 1); a.insert(a.end(), b.begin(), b.end()); const double len = b.size() / 6 / 48000.0;
        printf("stop: silent after %.0f ms, above 5 kHz %.0f dBFS\n", len * 1000, 20 * log10(Clicks(a, 0.1) + 1e-9)); Check(q.finished() && len > 0.14 && len < 0.175 && Clicks(a, 0.1) < 0.0005f, "stop fades out within 150 ms without a click");
        s = MakeShow("length 2\ngain 12\nreverb 2 0 5000\nobject a\nfile x.wav\nplay 0\ngain 24\nlfe 6\nat 0 0 0 360\n", sine); demo::Player l(s, rooms[0], 20, true); o = Play(l, 3); float pk = 0; for (float v : o) pk = std::max(pk, fabsf(v));
        printf("36 dB too loud: peak %.2f dBFS\n", 20 * log10(pk)); Check(pk <= DbToLin(-3) && pk > 0.5f, "even a far too loud score stays below -3 dBFS");
        s = MakeShow("length 10\nobject z\nfile x.wav\nplay 0\nat 0 0 1 10\nfree a\nfile x.wav\nfree b\nfile x.wav\n", sine); demo::Player f(s, rooms[0], 20, false, true); f.move(0.94f, -0.34f, 1); o = Play(f, 1); f.move(NAN, 5, 0); f.move(1e30f, -1e30f, 99); auto o2 = Play(f, 1); bool fin = true; for (float v : o2) fin &= Finite(v) != 0;
        Check(Db(o, 5, 0.5, 1) > Db(o, 1, 0.5, 1) + 10 && Db(o, 5, 0.5, 1) > Db(o, 4, 0.5, 1) + 10 && fin, "\"Your turn\": the sound follows the hand, nonsense positions do no harm");
    }
    {   // the delivered demo itself
        auto s = std::make_shared<demo::Show>(); std::string err; const bool ok = demo::LoadShow(L"demo", 48000, *s, err); if (!ok) printf("demo: %s\n", err.c_str()); Check(ok, "the delivered demo loads"); if (!ok) return;
        demo::Player p(s, rooms[0], 30, false); std::vector<float> o, b(6 * 480); o.reserve((size_t)(6 * 48000 * (s->score.length + 1))); gAllocs = 0; gCount = true; while (!p.finished()) { p.render(b.data(), 480); gCount = false; o.insert(o.end(), b.begin(), b.end()); gCount = true; } gCount = false;
        float pk = 0; bool fin = true; for (float v : o) { fin &= Finite(v) != 0; pk = std::max(pk, fabsf(v)); } const double secs = o.size() / 6 / 48000.0;
        printf("demo: %.1f s, peak %.2f dBFS, %ld allocations while playing\n", secs, 20 * log10(pk), gAllocs); Check(fin && pk <= DbToLin(-3), "demo: no NaN, peak at most -3 dBFS"); Check(gAllocs == 0, "playing never asks for memory"); Check(fabs(secs - s->score.length) < 0.2 && Clicks(std::vector<float>(o.end() - 6 * 480, o.end()), 0.005) < 0.001f, "demo: ends on time and in silence");
        bool named = true; double firstLfe = 1e9; for (auto& c : s->score.objects) for (auto& k : c.keys) if (k.v[demo::K_LFE] > demo::kOffDb) firstLfe = std::min(firstLfe, c.start);
        for (auto& c : s->score.speakers) { double own = Db(o, c.ch, c.from, c.from + 1.0), other = -200; for (int k = 0; k < 6; k++) if (k != c.ch) other = std::max(other, Db(o, k, c.from, c.from + 1.0)); printf("  %-3s introduced at %5.2f s: %6.1f dB, next loudest %6.1f dB\n", kCh[c.ch], c.from, own, other); named &= own > other + (c.ch == 3 ? 3 : 5); }
        Check(s->score.speakers.size() == 6 && named, "each speaker is introduced on its own channel"); Check(Db(o, 3, 0, firstLfe - 0.01) < -150 && Db(o, 3, firstLfe, firstLfe + 3) > -30, "the subwoofer is silent until the score sends something to it");
        bool sane = true; for (size_t k = 1; k < 8; k++) { demo::Player q(s, rooms[k], 80, true); for (int i = 0; i < 4200 && !q.finished(); i++) { q.render(b.data(), 480); for (float v : b) sane &= Finite(v) && fabsf(v) <= DbToLin(-3); } } Check(sane, "demo: the same limits hold in odd rooms");
        // damaged scores: whatever happens, no crash; and clear refusals
        std::vector<uint8_t> raw; demo::ReadAll(L"demo\\score.txt", 1u << 20, raw, err); int good = 0; for (int k = 0; k < 4000; k++) { std::string x(raw.begin(), raw.end()); for (int m = 1 + (int)(rng() % 6); m > 0; m--) { const size_t at = rng() % x.size(); if (rng() & 1) x[at] = (char)(rng() % 256); else x.erase(at, rng() % 40); } demo::Score sc; good += demo::ParseScore(x, sc, err); } printf("4000 damaged scores: %d still valid, the rest refused\n", good); Check(good < 4000, "damaged scores are handled");
    }
    {
        // each is a correct score with one thing wrong
        const char* good = "score 1\nlength 5\ntext 0 1 small \"hello\"\nobject a\nfile x.wav\nplay 0\nlook comet ff0000\nat 0 FL+1 1 10\njump 1 30 -1 10 gain=-3 lfe=off\n"; std::string err; demo::Score sc0; Check(demo::ParseScore(good, sc0, err), "a correct score is accepted");
        const char* swaps[][2] = {{"score 1", "score 2"}, {"score 1\n", ""}, {"length 5", "length nan"}, {"length 5", "length 1e9"}, {"length 5\n", ""}, {"object a", "object A"}, {"object a", "object"}, {"x.wav", "..\\x.wav"}, {"x.wav", "../x.wav"}, {"x.wav", "C:x.wav"}, {"x.wav", "x.exe"}, {"x.wav", "x"}, {"x.wav", ".flac"}, {"x.wav", "..\\x.flac"}, {"x.wav", "x.wav.flac"}, {"file x.wav\n", ""}, {"play 0\n", ""}, {"play 0", "play -1"}, {"play 0", "play 0 length=inf"},
            {"jump 1 ", "jump 0 "}, {"at 0 FL+1 1 10", "at 0 0 9 10"}, {"FL+1", "XL"}, {"FL+1", "FL+1.5"}, {"FL+1", "LFE"}, {"at 0 ", "at b1 "}, {"ff0000", "red"}, {"comet", "Comet"}, {"\"hello\"", "\"hello"}, {"gain=-3", "gain=99"}, {"gain=-3", "size=3"}, {"look", "foo"}, {"hello", "h\xc3\xa9llo"}, {"object a", "object a\nfile x.wav\nplay 0\nat 0 0 1 10\nobject a"}};
        int refused = 0, n = 0; for (auto& s : swaps) { std::string x = good; x.replace(x.find(s[0]), strlen(s[0]), s[1]); demo::Score sc; err.clear(); const bool ok = demo::ParseScore(x, sc, err); n++; if (!ok && !err.empty()) refused++; else printf("  accepted: %s -> %s\n", s[0], s[1]); } Check(refused == n, "wrong scores are refused with a message (also file names that leave the folder)");
        demo::Wav w; std::vector<uint8_t> d(4800, 7), f(4800); auto no = [&](std::vector<uint8_t> x) { err.clear(); demo::Wav y; return !demo::ParseWav(x, y, err) && !err.empty(); };
        bool ok = demo::ParseWav(MakeWav(1, 2, 48000, 16, d), w, err) && w.frames() == 1200 && demo::ParseWav(MakeWav(1, 1, 44100, 24, d), w, err) && w.frames() == 1600 && demo::ParseWav(MakeWav(3, 2, 48000, 32, f), w, err) && w.frames() == 600; Check(ok, "WAV files with 16, 24 and 32 bit are read");
        auto cut = MakeWav(1, 2, 48000, 16, d); cut.resize(2000); std::vector<uint8_t> nanData(800); for (size_t i = 0; i < 800; i += 4) { const uint32_t q = i % 8 ? 0x7fc00000u : 0x7f800000u; memcpy(&nanData[i], &q, 4); }
        demo::Wav nw; const bool nanOk = !demo::ParseWav(MakeWav(3, 1, 48000, 32, nanData), nw, err) || std::all_of(nw.s.begin(), nw.s.end(), [](float v) { return Finite(v) != 0; });
        Check(no({}) && no({'R', 'I', 'F', 'F'}) && no(cut) && no(MakeWav(1, 2, 48000, 8, d)) && no(MakeWav(1, 6, 48000, 16, d)) && no(MakeWav(1, 0, 48000, 16, d)) && no(MakeWav(1, 2, 0, 16, d)) && no(MakeWav(2, 2, 48000, 16, d)) && no(MakeWav(1, 2, 48000, 16, {})) && no(MakeWav(1, 2, 48000, 16, d, 0x7fffffff)) && nanOk, "damaged or unsuitable WAV files are refused with a message");
        const auto base = MakeWav(3, 2, 48000, 32, f); bool sane = true; for (int k = 0; k < 20000; k++) { auto x = base; for (int m = 1 + (int)(rng() % 4); m > 0; m--) x[rng() % 60] = (uint8_t)rng(); if (rng() % 3 == 0) x.resize(rng() % x.size()); demo::Wav y; if (demo::ParseWav(x, y, err)) sane &= y.ch >= 1 && y.ch <= 2 && y.rate >= 8000 && y.rate <= 96000 && y.s.size() <= x.size(); } Check(sane, "20000 randomly damaged WAV files do no harm");
        {   // FLAC: the delivered files come out exactly as they went in; damaged ones are refused
            demo::Score sc; std::vector<uint8_t> raw; demo::ReadAll(L"demo\\score.txt", 1u << 20, raw, err); demo::ParseScore(std::string(raw.begin(), raw.end()), sc, err); std::map<std::string, int> seen; int exact = 0; std::vector<uint8_t> one;
            for (auto* l : {&sc.objects, &sc.free}) for (auto& o : *l) if (!seen[o.file]++) { demo::Wav y; if (demo::ReadAll(L"demo\\" + std::wstring(o.file.begin(), o.file.end()), demo::kMaxFileBytes, raw, err) && demo::ParseSound(raw, y, err) && !memcmp(&raw[26], &Md5(Pcm16(y))[0], 16)) exact++; else printf("  %s: %s\n", o.file.c_str(), err.empty() ? "samples differ" : err.c_str()); if (o.file == "boom.flac") one = raw; }
            printf("%d of %zu sounds decoded exactly\n", exact, seen.size()); Check(exact == (int)seen.size() && exact > 30, "every sound of the demo decodes to exactly the samples that were packed");
            auto bad = [&](std::vector<uint8_t> x) { err.clear(); demo::Wav y; return !demo::ParseSound(x, y, err) && !err.empty(); }; int refused = 0; const int tries = 300; for (int k = 0; k < tries; k++) { auto x = one; x[one.size() / 4 + rng() % (one.size() / 2)] ^= (uint8_t)(1 + rng() % 255); refused += bad(x); }
            auto half = one; half.resize(one.size() / 2); auto noLen = one; noLen[21] &= 0xf0; noLen[22] = noLen[23] = noLen[24] = noLen[25] = 0; auto surround = one; surround[20] |= 0x0e; Check(refused == tries && bad(half) && bad(noLen) && bad(surround) && bad({'f', 'L', 'a', 'C'}) && bad(std::vector<uint8_t>(one.begin(), one.begin() + 42)), "damaged or unsuitable FLAC files are refused with a message");
            bool tame = true; for (int k = 0; k < 6000; k++) { auto x = one; for (int m = 1 + (int)(rng() % 8); m > 0; m--) x[rng() % (rng() % 4 ? x.size() : 60)] = (uint8_t)rng(); if (rng() % 4 == 0) x.resize(rng() % x.size()); demo::Wav y; if (demo::ParseFlac(x, y, err, false)) { tame &= y.ch >= 1 && y.ch <= 2 && y.rate >= 8000 && y.rate <= 96000 && y.s.size() <= 2 * demo::kMaxSamples; for (float v : y.s) tame &= fabsf(v) <= 1.f; } } Check(tame, "6000 randomly damaged FLAC files do no harm, also without the checksums");
        }
        demo::Show none; Check(!demo::LoadShow(L"no-such-folder", 48000, none, err) && err.find("score.txt") != std::string::npos, "a missing demo folder gives a clear message");
        std::vector<float> in(44100); for (size_t i = 0; i < in.size(); i++) in[i] = (float)sin(2 * kPi * 997 * i / 44100); auto r = demo::Resample(in, 44100, 48000); double sig = 0, e2 = 0; for (size_t i = 4800; i < 40000; i++) { const double x = sin(2 * kPi * 997 * i / 48000); sig += x * x; e2 += (r[i] - x) * (r[i] - x); } printf("44.1 to 48 kHz: %.0f dB clean\n", 10 * log10(sig / e2)); Check(abs((int)r.size() - 48000) < 4 && sig / e2 > 1e7, "other sample rates are converted cleanly");
    }
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);       // keep the output if a check crashes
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

    DemoChecks();
    printf("\n%s (%d failure%s)\n", failures ? "SOME CHECKS FAILED" : "ALL CHECKS PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
