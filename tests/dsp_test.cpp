// dsp_test.cpp - measures Mementoz's engine (src/mmz_engine.h) and fails when a number leaves its limit.
// MIT, (c) 2026 GreasyCratez.
#include "mmz_engine.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

using namespace mmz;
typedef std::vector<float> Buf;
constexpr double SR = 44100.0, TAU = 6.283185307179586;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL line %d: ", __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static double db(double a) { return 20.0 * std::log10(a + 1e-12); }
static Settings wet()                    // the delay alone, nothing moving, no noise
{
    Settings s; s.blend = 1.0f; s.feedback = 0.0f; s.depth = 0.0f; s.hiss = 0.0f; s.age = 0.0f; s.delay = 0.5f;
    return s;
}
template <class F> static void run(Engine& e, Settings& s, const Buf& x, Buf& L, Buf& R, F each)
{
    L.assign(x.size(), 0.0f); R = L;
    for (size_t p = 0; p < x.size(); p += 128)
    {
        const int n = (int)std::min<size_t>(128, x.size() - p);
        each((double)p / SR, s);
        e.process(s, &x[p], &x[p], &L[p], &R[p], n);
    }
}
static void render(const Settings& s0, const Buf& x, Buf& L, Buf& R)
{
    static Engine e; e.prepare(SR); Settings s = s0; run(e, s, x, L, R, [](double, Settings&) {});
}
static Buf sine(double f, double a, double sec) { Buf v((size_t)(sec * SR)); for (size_t i = 0; i < v.size(); ++i) v[i] = (float)(a * std::sin(TAU * f * (double)i / SR)); return v; }
static double amp(const Buf& v, double f, double t0, double len)       // the amplitude of one frequency
{
    double re = 0, im = 0, w = 0; const size_t a = (size_t)(t0 * SR), n = (size_t)(len * SR);
    for (size_t i = 0; i < n && a + i < v.size(); ++i) { const double h = 0.5 - 0.5 * std::cos(TAU * (double)i / (double)n); re += h * v[a + i] * std::cos(TAU * f * (double)i / SR); im += h * v[a + i] * std::sin(TAU * f * (double)i / SR); w += h; }
    return 2.0 * std::sqrt(re * re + im * im) / w;
}
static double rms(const Buf& v, double t0, double len) { double s = 0; const size_t a = (size_t)(t0 * SR), n = (size_t)(len * SR); for (size_t i = a; i < a + n && i < v.size(); ++i) s += (double)v[i] * v[i]; return std::sqrt(s / (double)n); }
static double peakOf(const Buf& v) { double p = 0; for (float x : v) p = std::max(p, (double)std::fabs(x)); return p; }
static bool finite(const Buf& v) { for (float x : v) if (!std::isfinite(x)) return false; return true; }

static void delayTimes()
{
    std::printf("-- delay (impulse peak):");
    const struct { float k; bool lg; double want; } c[] = { { 0.0f, false, 53 }, { 0.5f, false, 301.5 }, { 1.0f, false, 550 }, { 1.0f, true, 1100 } };
    for (auto& t : c)
    {
        Settings s = wet(); s.delay = t.k; s.longer = t.lg;
        Buf x((size_t)(2 * SR), 0.0f), L, R; for (int i = 0; i < 8; ++i) x[(size_t)(0.2 * SR) + (size_t)i] = 0.3f;
        render(s, x, L, R);
        size_t at = 0; for (size_t i = 0; i < L.size(); ++i) if (std::fabs(L[i]) > std::fabs(L[at])) at = i;
        const double ms = ((double)at / SR - 0.2) * 1000.0;
        std::printf(" %.1f ms (want %.0f)", ms, t.want);
        CHECK(std::fabs(ms - t.want) < t.want * 0.01 + 1.5, "delay %.1f", ms);
    }
    std::printf("\n");
}
static void bandwidth()
{
    const double f[] = { 100, 500, 900, 1500, 2500, 3200, 3800, 5000, 7000 };
    std::printf("-- wet response, dB re 500 Hz (-26 dBFS tone)\n      Hz ");
    for (double hz : f) std::printf("%7.0f", hz);
    std::printf("\n");
    double at25[3], at38[3], at70[3]; int k = 0;
    for (float d : { 0.0f, 0.5f, 1.0f })
    {
        Settings s = wet(); s.delay = d;
        double a[9]; int i = 0;
        for (double hz : f) { Buf L, R; render(s, sine(hz, 0.05, 2.0), L, R); a[i++] = amp(L, hz, 1.2, 0.7); }
        std::printf("  %4.0f ms", delaySec(d, false) * 1000.0);
        for (i = 0; i < 9; ++i) std::printf("%7.1f", db(a[i] / a[1]));
        std::printf("\n");
        at25[k] = db(a[4] / a[1]); at38[k] = db(a[6] / a[1]); at70[k] = db(a[8] / a[1]); ++k;
    }
    CHECK(at25[0] > 1.5 && at25[0] < 4.0, "short delay: +3 dB at 2.5 kHz, got %.1f", at25[0]);
    CHECK(at25[2] > -2.0 && at25[2] < 1.5, "long delay: flat at 2.5 kHz, got %.1f", at25[2]);
    CHECK(at38[2] < at38[0] - 2.0, "the band narrows with the delay");
    CHECK(at70[0] < -20 && at70[2] < -25, "nothing much above 7 kHz");
}
static void repeats()
{
    Settings s = wet(); s.feedback = 0.5f; s.delay = 0.6f;      // 351 ms
    Buf x((size_t)(5 * SR), 0.0f), L, R;
    double ph = 0; for (size_t i = 0; i < (size_t)(0.12 * SR); ++i) { ph += 220.0 / SR; ph -= std::floor(ph); x[(size_t)(0.1 * SR) + i] = (float)(0.3 * (2 * ph - 1)); }
    render(s, x, L, R);
    const double D = delaySec(0.6f, false);
    std::printf("-- repeats at %.0f ms, Feedback 50: level dB / share above 1.5 kHz dB\n  ", D * 1000);
    double prev = 0, first = 0, last = 0, lastHi = 0, firstHi = 0;
    for (int k = 1; k <= 8; ++k)
    {
        const double t0 = 0.1 + k * D, lv = db(rms(L, t0, 0.15));
        double hi = 0, lo = 0; for (int h = 1; h <= 20; ++h) { const double a = amp(L, 220.0 * h, t0, 0.13); (220.0 * h > 1500 ? hi : lo) += a * a; }
        const double share = 10 * std::log10(hi / (lo + 1e-20) + 1e-20);
        std::printf(" %d: %.1f/%.1f", k, lv, share);
        if (k > 1) CHECK(lv < prev - 1.0, "repeat %d is not softer", k);
        if (k == 1) { first = lv; firstHi = share; } if (k == 5) { last = lv; lastHi = share; }
        prev = lv;
    }
    std::printf("\n");
    CHECK(first - last > 8 && lastHi < firstHi - 6, "repeats must get softer and darker");
}
static void tracking()
{
    std::printf("-- compander tracking, 700 Hz steady, out minus in:");
    for (double lv : { -36.0, -20.0, -10.0 })
    {
        Settings s = wet(); Buf L, R; const double a = std::pow(10.0, lv / 20.0);
        render(s, sine(700, a, 2.0), L, R);
        const double d = db(amp(L, 700, 1.2, 0.7) / a);
        std::printf("  %.0f dBFS %+.2f dB", lv, d);
        CHECK(std::fabs(d) < 1.0, "tracking at %.0f: %.2f", lv, d);
    }
    std::printf("\n");
}
static void noise()
{
    Settings s; Buf x((size_t)(3 * SR), 0.0f), L, R; render(s, x, L, R);
    const double a = db(rms(L, 1.5, 1.4));
    s.hiss = 1.0f; s.age = 1.0f; render(s, x, L, R); const double b = db(rms(L, 1.5, 1.4));
    std::printf("-- idle noise: Init %.1f dBFS rms, Hiss and Age full %.1f dBFS\n", a, b);
    CHECK(a < -80 && b < -45, "noise");
}
static void modulation()
{
    std::printf("-- modulation on a 1 kHz tone (peak cents / Hz seen)\n");
    double maxC[2][2];
    for (int r = 0; r < 2; ++r) for (int d = 0; d < 2; ++d) for (float depth : { 0.25f, 1.0f })
    {
        Settings s = wet(); s.depth = depth; s.rate = (float)r; s.delay = d ? 0.5f : 0.0f;
        Buf L, R; render(s, sine(1000, 0.1, 9.0), L, R);
        std::vector<double> t, f; double prevT = -1;
        for (size_t i = (size_t)(2 * SR); i + 1 < L.size(); ++i)
            if (L[i] <= 0 && L[i + 1] > 0) { const double tz = ((double)i + L[i] / (L[i] - L[i + 1])) / SR; if (prevT > 0) { t.push_back(tz); f.push_back(1.0 / (tz - prevT)); } prevT = tz; }
        std::vector<double> c(f.size()); double hiC = 0;
        for (size_t i = 8; i + 8 < f.size(); ++i) { double m = 0; for (int k = -8; k < 8; ++k) m += f[i + k]; c[i] = 1200 * std::log2(m / 16 / 1000.0); hiC = std::max(hiC, std::fabs(c[i])); }
        int ups = 0; double a0 = 0, a1 = 0; bool low = false;
        for (size_t i = 8; i + 8 < f.size(); ++i) { if (c[i] < -0.4 * hiC) low = true; if (low && c[i] > 0.4 * hiC) { low = false; if (!ups) a0 = t[i]; a1 = t[i]; ++ups; } }
        const double hz = ups > 1 ? (ups - 1) / (a1 - a0) : 0;
        std::printf("   %s, depth %3.0f, delay %3.0f ms: %6.1f cents, %.2f Hz\n", r ? "vibrato" : "chorus ", depth * 100, delaySec(s.delay, false) * 1000, hiC, hz);
        if (depth == 1.0f) { maxC[r][d] = hiC; CHECK(std::fabs(hz - lfoHz((float)r)) < 0.1 * lfoHz((float)r), "rate %.2f", hz); }
    }
    CHECK(maxC[0][0] > 12 && maxC[1][0] > 30 && maxC[1][0] < 200 && maxC[0][1] < 250, "modulation depth");
}
static void runaway()
{
    Buf x((size_t)(60 * SR), 0.0f); for (size_t i = 0; i < 4000; ++i) x[i] = (float)(0.3 * std::sin(TAU * 440 * (double)i / SR));
    std::printf("-- still sounding after 20 s from Feedback:");
    for (float d : { 0.0f, 0.5f, 1.0f })
    {
        float at = -1;
        for (float fb = 0.4f; fb <= 1.001f; fb += 0.05f)
        {
            Settings s = wet(); s.feedback = fb; s.delay = d; s.hiss = 0.2f; Buf y(x.begin(), x.begin() + (size_t)(22 * SR)), L, R; render(s, y, L, R);
            if (rms(L, 20, 1.5) > 0.03) { at = fb; break; }
        }
        std::printf(" %.0f ms: %.0f %%", delaySec(d, false) * 1000, at * 100);
        CHECK(at > 0.45f && at < 0.96f, "oscillation point %.2f", at);
    }
    std::printf("\n-- 60 s at full Feedback (peak / rms of the last 5 s):");
    for (float d : { 0.0f, 0.5f, 1.0f }) for (float lv : { 0.4f, 1.0f })
    {
        Settings s = wet(); s.feedback = 1.0f; s.delay = d; s.level = lv; s.blend = 0.7f; s.hiss = 0.2f; Buf L, R; render(s, x, L, R);
        std::printf(" %.2f/%.2f", peakOf(L), rms(L, 55, 5));
        CHECK(finite(L) && peakOf(L) < 0.95 && rms(L, 55, 5) > 0.05, "runaway");
    }
    Engine e; e.prepare(SR); Settings s = wet(); s.feedback = 0.3f; Buf y(x.begin(), x.begin() + (size_t)(20 * SR)), L, R;
    run(e, s, y, L, R, [](double t, Settings& q) { q.runaway = t > 0.2 && t < 8.0; });
    std::printf("\n-- Runaway held 0.2..8 s at Feedback 30: rms %.2f held, %.4f ten seconds after\n", rms(L, 6, 1.5), rms(L, 18, 1.5));
    CHECK(rms(L, 6, 1.5) > 0.08 && rms(L, 18, 1.5) < 0.005, "runaway key");
}
static void thd()
{
    std::printf("-- THD of the dry side, 500 Hz at -14 dBFS, by Level:");
    double t[5]; int i = 0;
    for (float lv : { 0.0f, 0.4f, 0.6f, 0.8f, 1.0f })
    {
        Settings s; s.blend = 0.0f; s.level = lv; Buf L, R; render(s, sine(500, 0.2, 1.0), L, R);
        const double h1 = amp(L, 500, 0.3, 0.6); double h = 0; for (int k = 2; k <= 9; ++k) { const double a = amp(L, 500.0 * k, 0.3, 0.6); h += a * a; }
        t[i] = 100 * std::sqrt(h) / h1; std::printf("  %.0f: %.2f %% (%+.1f dB)", lv * 100, t[i], db(h1 / 0.2)); ++i;
    }
    std::printf("\n");
    CHECK(t[1] < 0.3 && t[4] > 5 && t[4] > t[3] && t[3] > t[2], "Level drive");
    // every harmonic that would fold back, looked for where it would land (below 20 kHz, away from real harmonics)
    std::printf("-- alias below the tone, dry side, -10 dBFS, by Level:");
    for (double f0 : { 2000.0, 5000.0 }) for (float lv : { 0.6f, 0.85f, 1.0f })
    {
        Settings q; q.blend = 0.0f; q.level = lv; Buf L, R; render(q, sine(f0, 0.3, 1.5), L, R);
        double worstA = 0;
        for (int k = 2; k <= 120; ++k)
        {
            const double f = std::fmod(k * f0, SR), at = f > SR / 2 ? SR - f : f;
            const double off = std::fmod(at, f0);
            if (at < 30 || at > 20000 || std::min(off, f0 - off) < 25) continue;
            const double a = amp(L, at, 0.4, 1.0); if (std::getenv("ALIAS") && a > 0.0005) std::printf("\n   k %d at %.0f: %.1f", k, at, db(a / amp(L, f0, 0.4, 1.0)));
            worstA = std::max(worstA, a);
        }
        const double al = db(worstA / amp(L, f0, 0.4, 1.0));
        std::printf("  %.0f Hz at %.0f: %.1f dB", f0, lv * 100, al);
        CHECK(al < -55, "alias %.0f Hz at Level %.0f: %.1f", f0, lv * 100, al);
    }
    std::printf("\n");
}
static void clicks()
{
    // the biggest step of the second difference: a click stands far above what the moving signal itself does
    auto worst = [](const Buf& v) { double m = 0; for (size_t i = (size_t)(1.0 * SR) + 2; i < v.size(); ++i) m = std::max(m, (double)std::fabs(v[i] - 2 * v[i - 1] + v[i - 2])); return m; };
    Buf x = sine(220, 0.2, 6.0), L, R;
    static Engine e;
    const char* what[] = { "nothing", "Delay (small steps)", "Blend", "Level", "Long", "Tone", "Spread", "Engage (cut)", "Engage (tails)", "Output", "Feedback", "Runaway" };
    double still = 0;
    std::printf("-- clicks, largest second difference:");
    for (int w = 0; w < 12; ++w)
    {
        e.prepare(SR); Settings c = wet(); c.blend = 0.5f; c.feedback = 0.3f;
        run(e, c, x, L, R, [w](double t, Settings& q) { const int k = (int)(t * 4); if (w == 1) q.delay = 0.5f + 0.02f * (float)(k % 3); if (w == 2) q.blend = k % 2 ? 0.3f : 0.8f; if (w == 3) q.level = k % 3 ? 0.4f : 0.55f; if (w == 4) q.longer = (k % 7) > 3; if (w == 5) q.tone = k % 3 ? 0.5f : 0.2f; if (w == 6) q.spread = k % 2 ? 0.0f : 1.0f; if (w == 7) { q.engage = k % 2 == 0; q.tails = false; } if (w == 8) { q.engage = k % 2 == 0; q.tails = true; } if (w == 9) q.outputDb = k % 2 ? 0.0f : -12.0f; if (w == 10) q.feedback = k % 2 ? 0.1f : 0.6f; if (w == 11) q.runaway = k % 4 == 1; });
        const double m = worst(L); if (w == 0) still = m;
        size_t at = 0; for (size_t i = (size_t)(1.0 * SR) + 2; i < L.size(); ++i) if (std::fabs(L[i] - 2 * L[i - 1] + L[i - 2]) >= (float)m * 0.999f) { at = i; break; }
        if (std::getenv("CLICKAT")) std::printf("[%.4f s]", (double)at / SR);
        std::printf("  %s %.4f", what[w], m);
        CHECK(m < still * 3 + 0.004, "click from %s", what[w]);
    }
    std::printf("\n");
    // a whole-range Delay move bends the pitch (that is the machine): it must stay bounded by what a 10 x bend of the tone does
    e.prepare(SR); Settings c = wet();
    run(e, c, x, L, R, [](double t, Settings& q) { q.delay = ((int)(t * 2) % 2) ? 1.0f : 0.0f; });
    std::printf("-- Delay thrown end to end: %.4f (a 10 x bend of the test tone alone is %.4f)\n", worst(L), 0.2 * std::pow(TAU * 2200 / SR, 2));
    CHECK(worst(L) < 1.2 * 0.2 * std::pow(TAU * 2200 / SR, 2), "delay throw");
}
static void bypass()
{
    std::mt19937 g(3); std::uniform_real_distribution<float> u(-0.9f, 0.9f);
    Buf x((size_t)(4 * SR)); for (float& v : x) v = u(g);
    Settings s; s.engage = false; s.tails = false; s.outputDb = -6; Buf L, R; render(s, x, L, R);
    CHECK(L == x && R == x, "bypass must be bit-exact");
    Engine e; e.prepare(SR); s = Settings{}; s.tails = true; s.feedback = 0.9f; Buf y = x; for (size_t i = (size_t)(0.5 * SR); i < y.size(); ++i) y[i] = 0;
    Buf z((size_t)(30 * SR), 0.0f); std::copy(y.begin(), y.end(), z.begin()); for (size_t i = (size_t)(28 * SR); i < z.size(); ++i) z[i] = u(g);
    run(e, s, z, L, R, [](double t, Settings& q) { q.engage = t < 0.6; });
    bool same = true; for (size_t i = (size_t)(29 * SR); i < z.size(); ++i) same = same && L[i] == z[i] && R[i] == z[i];
    std::printf("-- bypass: bit-exact with Tails off; with Tails on the echoes ring (rms %.3f at 1.5 s), then the wire is bit-exact: %s\n", rms(L, 1.5, 0.5), same ? "yes" : "NO");
    CHECK(rms(L, 1.5, 0.5) > 0.005 && same, "tails");
}
static void bendOff()
{
    std::mt19937 g(9); std::uniform_real_distribution<float> u(-0.4f, 0.4f);
    Buf x((size_t)(3 * SR)); for (float& v : x) v = u(g);
    Settings a; a.blend = 1.0f; a.depth = 0.6f; a.feedback = 0.7f; Settings b = a; b.bFinger = b.bLeak = b.bStarve = b.bBias = b.bBleed = b.bPump = 1.0f; b.chips = 2;
    Buf L1, R1, L2, R2; render(a, x, L1, R1); render(b, x, L2, R2);
    CHECK(L1 == L2 && R1 == R2, "Bend off must be bit-identical");
    float* bend[] = { &b.bFinger, &b.bLeak, &b.bStarve, &b.bBias, &b.bBleed, &b.bPump };
    for (float* p : bend) *p = 0.0f; b.chips = 0; b.bend = true;
    std::printf("-- Bend off: bit-identical. Each bend changes the sound by (dB re stock):");
    for (int k = 0; k < 8; ++k)
    {
        Settings c = b; float* q[] = { &c.bFinger, &c.bLeak, &c.bStarve, &c.bBias, &c.bBleed, &c.bPump };
        if (k < 6) *q[k] = 0.8f; else c.chips = k - 5;
        render(c, x, L2, R2); double d = 0, s = 0; for (size_t i = 0; i < L1.size(); ++i) { d += (double)(L1[i] - L2[i]) * (L1[i] - L2[i]); s += (double)L1[i] * L1[i]; }
        const double r = 10 * std::log10(d / s + 1e-20); std::printf(" %.0f", r);
        CHECK(finite(L2) && peakOf(L2) < 1.0 && r > -30, "bend %d does too little", k);
    }
    std::printf("\n");
}
static void stress()
{
    std::mt19937 g(11); std::uniform_real_distribution<float> u(0.0f, 1.0f);
    Buf x((size_t)(30 * SR)); for (float& v : x) v = 1.6f * u(g) - 0.8f;
    Engine e; e.prepare(SR); Settings s; Buf L, R; L.assign(x.size(), 0); R = L;
    for (size_t p = 0; p < x.size();)
    {
        if (u(g) < 0.02f)
        {
            float* f[] = { &s.blend, &s.level, &s.feedback, &s.rate, &s.depth, &s.delay, &s.tone, &s.duck, &s.spread, &s.age, &s.hiss, &s.lowCut, &s.bFinger, &s.bLeak, &s.bStarve, &s.bBias, &s.bBleed, &s.bPump };
            for (float* q : f) if (u(g) < 0.3f) *q = u(g) < 0.2f ? 1.0f : u(g);
            s.engage = u(g) < 0.8f; s.longer = u(g) < 0.4f; s.tails = u(g) < 0.5f; s.runaway = u(g) < 0.2f; s.bend = u(g) < 0.5f; s.chips = (int)(u(g) * 2.99f);
            s.syncSec = u(g) < 0.2f ? 0.02 + 4 * u(g) : 0.0; s.outputDb = -24 + 24 * u(g);
        }
        const int n = (int)std::min<size_t>(32 + (size_t)(u(g) * 480), x.size() - p);
        e.process(s, &x[p], &x[p], &L[p], &R[p], n); p += (size_t)n;
    }
    CHECK(finite(L) && finite(R) && peakOf(L) < 1.0 && peakOf(R) < 1.0, "stress: peak %.2f", peakOf(L));
    std::printf("-- 30 s of random knobs, switches and block sizes: finite, peak %.2f\n", std::max(peakOf(L), peakOf(R)));
}
static void cpu()
{
    Buf x = sine(330, 0.3, 30.0), L, R;
    for (int k = 0; k < 2; ++k)
    {
        Settings s; s.depth = 0.7f; s.feedback = 0.8f; s.spread = 0.5f; s.delay = k ? 0.0f : 0.6f;
        if (k) { s.bend = true; s.bFinger = s.bLeak = s.bStarve = s.bBias = s.bBleed = s.bPump = 0.6f; s.chips = 2; }
        const auto t0 = std::chrono::steady_clock::now(); render(s, x, L, R);
        const double pc = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 30.0 * 100.0;
        std::printf("-- CPU, %s: %.2f %% of one PC core\n", k ? "worst (all bends, shortest delay)" : "stock", pc);
        CHECK(pc < 3.0, "cpu");
    }
}

int main()
{
    delayTimes(); bandwidth(); repeats(); tracking(); noise(); modulation(); runaway(); thd(); clicks(); bypass(); bendOff(); stress(); cpu();
    std::printf(fails ? "dsp_test: %d FAILURES\n" : "dsp_test: all passed\n", fails);
    return fails ? 1 : 0;
}
