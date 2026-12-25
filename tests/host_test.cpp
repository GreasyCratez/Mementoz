// The real plugin class behind its VST2 face, with a host that answers audioMasterGetTime (the MPC always has a tempo):
// synced delays follow it, every program renders sensibly, the lamp thread starts, stays quiet and stops.
// host_test demos: also writes the six demo files to build/demos/.
#include "../src/Mementoz.cpp"

#include <cstring>
#include <random>

static VstTimeInfo ti;
static std::atomic<int> automates{ 0 };
static VstIntPtr host(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    if (op == audioMasterAutomate) ++automates;
    if (op == audioMasterGetTime) return reinterpret_cast<VstIntPtr>(&ti);
    return op == 1 ? 2400 : 0;
}
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL line %d: ", __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)
typedef std::vector<float> Buf;
constexpr double SR = 44100.0, TAU = 6.283185307179586;

struct Box
{
    AEffect* e;
    Box(double bpm, int program)
    {
        e = VSTPluginMain(host);
        e->dispatcher(e, effOpen, 0, 0, nullptr, 0.0f);
        e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, (float)SR);
        e->dispatcher(e, effSetBlockSize, 0, 128, nullptr, 0.0f);
        e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0.0f);
        e->dispatcher(e, effSetProgram, 0, program, nullptr, 0.0f);
        std::memset(&ti, 0, sizeof ti);
        ti.tempo = bpm; ti.sampleRate = SR; ti.flags = kVstTempoValid | kVstPpqPosValid | kVstTransportPlaying;
    }
    ~Box() { e->dispatcher(e, effClose, 0, 0, nullptr, 0.0f); }
    void set(int p, float v) { mpc::Plugin* pl = static_cast<mpc::Plugin*>(e->object); e->setParameter(e, p, pl->param(p).toNormalised(v)); }
    template <class F> void run(const Buf& x, Buf& L, Buf& R, F each)
    {
        L = x; R = x;
        for (size_t p = 0; p < x.size(); p += 128)
        {
            each((double)p / SR);
            float* io[2] = { &L[p], &R[p] };
            ti.samplePos = (double)p; ti.ppqPos = (double)p * ti.tempo / (60.0 * SR);
            e->processReplacing(e, io, io, (int)std::min<size_t>(128, x.size() - p));
        }
    }
};

// ---- small instruments for the demos ----
static Buf drums(double sec)
{
    std::mt19937 g(5); std::uniform_real_distribution<float> u(-1, 1); Buf v((size_t)(sec * SR), 0.0f); const double beat = 0.5;
    auto add = [&](double t, int kind) { double ph = 0; float lp = 0; for (int i = 0; i < 12000; ++i) { const size_t k = (size_t)(t * SR) + (size_t)i; if (k >= v.size()) break; const double s = i / SR; if (kind == 0) { ph += (48 + 110 * std::exp(-s * 38)) / SR; v[k] += (float)(0.5 * std::sin(TAU * ph) * std::exp(-s * 11)); } else if (kind == 1) { ph += 185 / SR; v[k] += (float)(0.22 * std::sin(TAU * ph) * std::exp(-s * 24) + 0.20 * u(g) * std::exp(-s * 19)); } else { const float n = u(g); lp += 0.4f * (n - lp); v[k] += (float)(0.10 * (n - lp) * std::exp(-s * 75)); } } };
    for (int b = 0; b * beat < sec - 2.5; ++b) { add(b * beat, b % 2); if (b % 8 == 5) add((b + 0.75) * beat, 0); add(b * beat, 2); add((b + 0.5) * beat, 2); }
    return v;
}
static Buf keys(double sec)
{
    Buf v((size_t)(sec * SR), 0.0f); static const int ch[4][4] = { { 57, 60, 64, 67 }, { 53, 57, 60, 64 }, { 48, 55, 60, 64 }, { 55, 59, 62, 66 } };
    for (int b = 0; b < 4; ++b) for (int n = 0; n < 4; ++n) for (int rep = 0; rep < 2; ++rep) { const double t0 = b * 2.0 + rep * 0.75 + n * 0.012, f = 440 * std::pow(2, (ch[b][n] - 69) / 12.0); for (int i = 0; i < 60000; ++i) { const size_t k = (size_t)(t0 * SR) + (size_t)i; if (k >= v.size()) break; const double s = i / SR; v[k] += (float)(0.09 * std::exp(-s * 3.2) * std::min(1.0, s * 400) * std::sin(TAU * f * s + 1.3 * std::exp(-s * 5) * std::sin(TAU * f * s))); } }
    return v;
}
static void wav(const char* name, const Buf& L, const Buf& R)
{
    const std::string path = std::string("build/demos/") + name; std::FILE* f = std::fopen(path.c_str(), "wb"); if (f == nullptr) { CHECK(false, "cannot write %s", path.c_str()); return; }
    const uint32_t n = (uint32_t)L.size() * 4, sr = 44100, br = sr * 4, riff = 36 + n, sixteen = 16; const uint16_t fmt[2] = { 1, 2 }, tail[2] = { 4, 16 };
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&sixteen, 4, 1, f); std::fwrite(fmt, 2, 2, f); std::fwrite(&sr, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(tail, 2, 2, f); std::fwrite("data", 1, 4, f); std::fwrite(&n, 4, 1, f);
    double pk = 0, s = 0; for (size_t i = 0; i < L.size(); ++i) { const int16_t q[2] = { (int16_t)std::lround(32767 * std::max(-1.0f, std::min(1.0f, L[i]))), (int16_t)std::lround(32767 * std::max(-1.0f, std::min(1.0f, R[i]))) }; std::fwrite(q, 2, 2, f); pk = std::max(pk, (double)std::fabs(L[i])); s += (double)L[i] * L[i]; }
    std::fclose(f); std::printf("   %-22s peak %.2f, %.1f dB rms\n", name, pk, 10 * std::log10(s / (double)L.size() + 1e-12)); CHECK(pk < 0.95 && s > 0, "%s", name);
}

int main(int argc, char** argv)
{
    // a click comes back one division later, whatever the tempo (folded by octaves into the chips' range)
    for (double bpm : { 120.0, 93.0, 60.0 }) for (int div : { 3, 5, 8 }) for (int lg = 0; lg < 2; ++lg)
    {
        Box b(bpm, 0); b.set(kSync, 1); b.set(kDivision, (float)div); b.set(kLong, (float)lg); b.set(kBlend, 100); b.set(kFeedback, 0); b.set(kDepth, 0); b.set(kHiss, 0); b.set(kAge, 0);
        Buf x((size_t)(3 * SR), 0.0f), L, R; for (int i = 0; i < 8; ++i) x[(size_t)(0.5 * SR) + (size_t)i] = 0.3f;
        b.run(x, L, R, [](double) {}); size_t at = 0; for (size_t i = 0; i < L.size(); ++i) if (std::fabs(L[i]) > std::fabs(L[at])) at = i;
        const double got = (double)at / SR - 0.5, want = mmz::foldDelay(kDivQuarters[div] * 60.0 / bpm, lg != 0);
        CHECK(std::fabs(got - want) < 0.004, "%.0f BPM %s: %.4f s, wanted %.4f", bpm, kDivName[div], got, want);
    }
    std::printf("-- synced delays land within 4 ms (120, 93, 60 BPM; 1/4, 1/8D, 1/16D; normal and Long)\n");

    int np; { Box b(120, 0); np = b.e->numPrograms; }
    const Buf d = drums(6), ks = keys(9.5);
    for (int k = 0; k < np; ++k) for (const Buf* x : { &d, &ks })
    {
        Box b(120, k); Buf L, R; b.run(*x, L, R, [](double) {}); double pk = 0, s = 0; bool fin = true;
        for (size_t i = 0; i < L.size(); ++i) { fin = fin && std::isfinite(L[i]) && std::isfinite(R[i]); pk = std::max(pk, (double)std::max(std::fabs(L[i]), std::fabs(R[i]))); s += (double)L[i] * L[i]; }
        CHECK(fin && pk < 0.9 && std::sqrt(s / (double)L.size()) > 0.01, "program %d: peak %.3f rms %.4f", k, pk, std::sqrt(s / (double)L.size()));
    }
    std::printf("-- %d programs rendered with drums and keys\n", np);

    // the lamp: quiet for two seconds after the start, then only when it changes, nothing when nothing plays
    {
        automates = 0; Box b(120, 0); b.set(kLevel, 90); Buf L, R; const Buf x = drums(6); const auto t0 = std::chrono::steady_clock::now(); int early = 0;
        b.run(x, L, R, [&](double t) { std::this_thread::sleep_until(t0 + std::chrono::duration<double>(t)); if (t < 1.7) early = automates; });
        const int moved = automates; std::this_thread::sleep_for(std::chrono::milliseconds(300)); const int rest0 = automates; std::this_thread::sleep_for(std::chrono::milliseconds(700));
        std::printf("-- overload lamp: %d messages in the first 1.7 s, %d in the next 4.3 s, %d when nothing plays\n", early, moved - early, (int)automates - rest0);
        CHECK(early == 0 && moved > 0 && moved < 70 && automates == rest0, "lamp traffic");
    }

    if (argc > 1 && std::strcmp(argv[1], "demos") == 0)
    {
        Buf L, R; auto still = [](double) {};
        { Box b(120, 0); b.run(keys(13), L, R, still); wav("1-keys-init.wav", L, R); }
        { Box b(120, 3); b.run(keys(11), L, R, still); wav("2-chorus.wav", L, R); }
        { Box b(120, 6); b.run(drums(12), L, R, still); wav("3-dub-drums.wav", L, R); }
        { Box b(120, 0); b.set(kFeedback, 55); Buf x = keys(16); for (size_t i = (size_t)(4 * SR); i < x.size(); ++i) x[i] = 0; b.run(x, L, R, [&](double t) { b.set(kRunaway, t > 5 && t < 9 ? 1.0f : 0.0f); b.set(kDelay, t < 6.5 ? 55.0f : t < 8 ? 25.0f : 75.0f); }); wav("4-runaway-bend.wav", L, R); }
    }
    std::printf(fails ? "host_test: %d FAILURES\n" : "host_test: all passed\n", fails);
    return fails ? 1 : 0;
}
