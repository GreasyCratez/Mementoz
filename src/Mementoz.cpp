// Mementoz.cpp - a warm analog delay with chorus and vibrato, for standalone MPCs. Modelled on the big 1970s box.
//
// SPDX-License-Identifier: MIT
//
// The sound (and the signal-flow picture) is in src/mmz_engine.h, the parameter list in src/mmz_params.h. This file maps
// the parameters and the MPC's tempo to the engine and lights the OVERLOAD lamp.
//
// Threads: a screen thread writes and announces the one read-only display value (the Limitz / Pumpz pattern): the lamp,
// only when it changes, at most 15 times a second, nothing for two seconds after a load. process() never calls the host
// (the exception: the short report after a preset pick, gc_preset_report.h) and shares only relaxed atomics with that
// thread. prepare() / reset() may arrive on another thread, so they only leave a note.

#include "mpc_plugin.h"
#include "gc_preset_report.h"   // the MPC's knobs follow a preset pick
#include "mmz_engine.h"
#include "mmz_params.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <initializer_list>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace mmp;

class Mementoz : public mpc::Plugin
{
public:
    Mementoz() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        auto knob = [&](const char* id, const char* name, float def) { addParam(floatParam(id, name, 0.0f, 100.0f, def, "", 1)); };
        auto list = [&](const char* id, const char* name, std::vector<std::string> c, int def) { addParam(choiceParam(id, name, std::move(c), def)); };
        addParam(floatParam("output", "Output", -24.0f, 12.0f, 0.0f, "", 1));
        // the face
        knob("blend", "Blend", 45.0f);
        knob("level", "Level", 40.0f);                             // the input stage: unity at 40
        knob("feedback", "Feedback", 38.0f);
        knob("chvib", "Chorus / Vibrato", 0.0f);                   // the clock LFO: slow chorus .. fast vibrato
        knob("depth", "Depth", 25.0f);
        knob("delay", "Delay", 55.0f);
        addParam(boolParam("engage", "Engage", true));
        // ours
        addParam(boolParam("sync", "Sync", false));
        list("division", "Division", { kDivName, kDivName + kNumDivs }, 5);
        addParam(boolParam("long", "Long", false));
        addParam(floatParam("tone", "Tone", -100.0f, 100.0f, 0.0f, "", 0));
        knob("duck", "Ducking", 0.0f);
        knob("spread", "Spread", 0.0f);
        addParam(boolParam("tails", "Tails", true));
        addParam(boolParam("runaway", "Runaway", false));
        knob("age", "Age", 15.0f);
        knob("hiss", "Hiss", 20.0f);
        knob("lowcut", "Low Cut", 0.0f);
        // BENT: every one is inert while Bend is down
        knob("b_finger", "Clock Finger", 0.0f);
        knob("b_leak", "Leak", 0.0f);
        knob("b_starve", "Starve", 0.0f);
        knob("b_bias", "Bias", 0.0f);
        knob("b_bleed", "Bleed", 0.0f);
        knob("b_pump", "Pump", 0.0f);
        list("b_chips", "Chips", { "STOCK", "TAP", "LOOP" }, 0);
        addParam(boolParam("b_bend", "Bend", false));
        {
            Param p = floatParam("d_over", "Overload", 0.0f, 1.0f, 0.0f, "", 0);
            p.automatable = false;
            addParam(p);
        }
        if (numParams() != kNumParams) mpc::log("Mementoz: parameter count mismatch");
        addPrograms();
    }

    ~Mementoz() override { stopScreen(); }

    // Called by the entry point below: the thread never sees a half-built or half-deleted plugin.
    void startScreen()
    {
#if !defined(__wasm__)
        if (!screen_.joinable()) screen_ = std::thread([this] { screenLoop(); });
#endif
    }
    void stopScreen()
    {
        { std::lock_guard<std::mutex> lk(mutex_); quit_.store(true); }
        wake_.notify_all();
        if (screen_.joinable()) screen_.join();
    }

    void restDisplay(bool on)                                      // while a state is written the lamp lies still
    {
        saving_.store(on);
        if (on) setNormalised(kOverload, 0.0f);
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override
    {
        pendingFs_.store(sampleRate > 1000.0 ? sampleRate : 48000.0, std::memory_order_release);
    }
    void reset() override
    {
        resetPending_.store(true, std::memory_order_release);
        quiet_.store(true, std::memory_order_release);
    }

    void process(mpc::ProcessContext& ctx) override
    {
        mpc::ScopedDenormalsOff noDenormals;
        const double fs = pendingFs_.exchange(0.0, std::memory_order_acq_rel);
        if (fs > 0.0) { engine_.prepare(fs); resetPending_.store(false); ready_ = true; }
        if (!ready_) { engine_.prepare(ctx.sampleRate); ready_ = true; }
        if (resetPending_.exchange(false, std::memory_order_acq_rel)) engine_.reset();
        if (ctx.numInputs < 1 || ctx.numOutputs < 1) return;
        const mpc::Transport& t = ctx.transport;
        const double bpm = t.valid && t.tempoValid && t.bpm > 1.0 ? t.bpm : 120.0;
        const mmz::Settings s = settings(bpm);
        const float* inL = ctx.inputs[0];
        const float* inR = ctx.numInputs > 1 ? ctx.inputs[1] : inL;
        if (ctx.numOutputs > 1) engine_.process(s, inL, inR, ctx.outputs[0], ctx.outputs[1], ctx.numFrames);
        else
            for (int p = 0; p < ctx.numFrames; p += kScratch)
                engine_.process(s, inL + p, inR + p, ctx.outputs[0] + p, scratch_, std::min(kScratch, ctx.numFrames - p));
        over_.store(engine_.overload(), std::memory_order_relaxed);
    }

    bool formatValue(int index, float v, std::string& out) override
    {
        char b[32];
        const int iv = (int)std::lround(v);
        switch (index)
        {
            case kOutput: std::snprintf(b, sizeof b, "%+.1f dB", (double)v); break;
            case kDelay:
            {
                if (getBool(kSync)) { out = kDivName[division()]; return true; }
                std::snprintf(b, sizeof b, "%d ms", (int)std::lround(mmz::delaySec(v * 0.01f, getBool(kLong)) * 1000.0f));
                break;
            }
            case kChVib:
            {
                const float hz = mmz::lfoHz(v * 0.01f);
                std::snprintf(b, sizeof b, "%s %.1f", hz < 2.0f ? "Cho" : "Vib", (double)hz);
                break;
            }
            case kLevel:
            {
                const float db = mmz::levelDb(v * 0.01f);
                std::snprintf(b, sizeof b, "%+.0f dB", (double)(std::fabs(db) < 0.5f ? 0.0f : db));
                break;
            }
            case kTone: std::snprintf(b, sizeof b, iv == 0 ? "Stock" : "%+d", iv); break;
            case kDuck: case kSpread: case kHiss: case kBFinger: case kBLeak: case kBStarve: case kBBias: case kBBleed: case kBPump:
                if (iv <= 0) { out = "Off"; return true; }
                std::snprintf(b, sizeof b, "%d %%", iv); break;
            case kLowCut:
                if (iv <= 0) { out = "Off"; return true; }
                std::snprintf(b, sizeof b, "%d Hz", (int)std::lround(30.0f * std::pow(2.0f, v * 0.04f))); break;
            case kBlend: case kFeedback: case kDepth: case kAge: std::snprintf(b, sizeof b, "%d %%", iv); break;
            case kOverload: out.clear(); return true;
            default: return false;
        }
        out = b;
        return true;
    }

private:
    static constexpr int kScratch = 1024;

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Mementoz";
        i.vendor = "GreasyCratez";
        i.uniqueId = MPC_FOURCC('M', 'm', 't', 'z');   // == "uid" in plugin.json
        i.version = 1000;                                 // 0.1.0 = X*10000 + Y*1000 + Z*10
        i.isInstrument = false;
        i.numInputs = 2;
        i.numOutputs = 2;
        i.sendsMidi = false;
        i.wantsMidi = false;
        i.tailSamples = 48000 * 30;
        return i;
    }

    int pick(int p, int count) const { const int v = getInt(p); return v < 0 ? 0 : (v >= count ? count - 1 : v); }
    int division() const { return pick(kDivision, kNumDivs); }

    mmz::Settings settings(double bpm) const
    {
        auto u = [&](int p) { return get(p) * 0.01f; };
        mmz::Settings s;
        s.outputDb = get(kOutput);
        s.blend = u(kBlend); s.level = u(kLevel); s.feedback = u(kFeedback); s.rate = u(kChVib); s.depth = u(kDepth); s.delay = u(kDelay);
        s.engage = getBool(kEngage); s.longer = getBool(kLong); s.tails = getBool(kTails); s.runaway = getBool(kRunaway);
        if (getBool(kSync)) s.syncSec = kDivQuarters[division()] * 60.0 / bpm;
        s.tone = 0.5f + 0.5f * u(kTone); s.duck = u(kDuck); s.spread = u(kSpread); s.age = u(kAge); s.hiss = u(kHiss); s.lowCut = u(kLowCut);
        s.bend = getBool(kBend);
        s.bFinger = u(kBFinger); s.bLeak = u(kBLeak); s.bStarve = u(kBStarve); s.bBias = u(kBBias); s.bBleed = u(kBBleed); s.bPump = u(kBPump);
        s.chips = pick(kBChips, 3);
        return s;
    }

    void addPrograms()
    {
        std::vector<float> def((size_t)numParams());
        for (int i = 0; i < numParams(); ++i) def[(size_t)i] = param(i).def;
        struct KV { int p; float v; };
        auto prog = [&](const char* name, std::initializer_list<KV> kv) {
            std::vector<float> v = def;
            for (const KV& x : kv) v[(size_t)x.p] = x.v;
            addProgram(name, v);
        };
        prog("Init", {});
        prog("Slapback Diner", { { kDelay, 12 }, { kFeedback, 12 }, { kBlend, 48 }, { kDepth, 0 } });
        prog("Long Warm Tail", { { kDelay, 92 }, { kFeedback, 55 }, { kDepth, 22 }, { kSpread, 25 } });
        prog("Seasick Chorus", { { kDelay, 0 }, { kFeedback, 0 }, { kBlend, 52 }, { kChVib, 8 }, { kDepth, 90 }, { kSpread, 40 } });
        prog("Shimmy Vibrato", { { kDelay, 0 }, { kFeedback, 0 }, { kBlend, 100 }, { kChVib, 85 }, { kDepth, 75 } });
        prog("Dotted Dream", { { kSync, 1 }, { kDivision, 5 }, { kFeedback, 48 }, { kDepth, 32 }, { kChVib, 10 }, { kSpread, 45 } });
        prog("Dub Fade Out", { { kOutput, -1.0f }, { kSync, 1 }, { kDivision, 3 }, { kFeedback, 64 }, { kBlend, 48 }, { kTone, -35 }, { kLowCut, 40 }, { kDuck, 25 }, { kDepth, 15 } });
        prog("Hot Front End", { { kOutput, -11.0f }, { kLevel, 78 }, { kDelay, 45 }, { kFeedback, 34 } });
        prog("Ducked Vocal", { { kDuck, 75 }, { kBlend, 55 }, { kFeedback, 46 }, { kDelay, 70 }, { kTone, 20 } });
        prog("Wide Electric Piano", { { kSpread, 90 }, { kDelay, 40 }, { kFeedback, 30 }, { kChVib, 18 }, { kDepth, 55 }, { kBlend, 42 } });
        prog("Twice As Far", { { kLong, 1 }, { kDelay, 82 }, { kFeedback, 52 }, { kTone, -20 }, { kDepth, 30 } });
        prog("Smeared Drums", { { kOutput, -7.0f }, { kDelay, 6 }, { kFeedback, 62 }, { kBlend, 34 }, { kLevel, 58 }, { kLowCut, 35 }, { kDepth, 10 } });
        prog("Attic Find", { { kAge, 85 }, { kHiss, 55 }, { kDepth, 42 }, { kChVib, 4 }, { kTone, -25 }, { kDelay, 62 }, { kFeedback, 46 } });
        prog("Edge Of Howl", { { kOutput, -1.0f }, { kFeedback, 62 }, { kDelay, 40 }, { kDepth, 18 }, { kBlend, 40 } });
        prog("Bent: Finger On Clock", { { kBend, 1 }, { kBFinger, 45 }, { kFeedback, 50 }, { kDelay, 48 }, { kSpread, 40 } });
        prog("Bent: Flat Battery", { { kBend, 1 }, { kBStarve, 62 }, { kBBias, 45 }, { kFeedback, 52 }, { kLevel, 55 }, { kOutput, -5.0f } });
        prog("Bent: Loose Chips", { { kOutput, 1.0f }, { kBend, 1 }, { kBChips, 1 }, { kBBleed, 40 }, { kBPump, 25 }, { kSync, 1 }, { kDivision, 3 }, { kFeedback, 45 } });
    }

    // ---- screen thread ----
    void screenLoop()
    {
        int wait = 30;                                             // about two seconds of peace after an open or a load
        std::unique_lock<std::mutex> lk(mutex_);
        while (!quit_.load())
        {
            wake_.wait_for(lk, std::chrono::milliseconds(66), [this] { return quit_.load(); });
            if (quit_.load()) break;
            if (quiet_.exchange(false, std::memory_order_acq_rel)) { wait = 30; shown_ = -1.0f; }
            if (wait > 0) { --wait; continue; }
            show(over_.load(std::memory_order_relaxed) ? 1.0f : 0.0f);
        }
    }
    void show(float norm)                                          // announced only when it changed (or something else wrote it)
    {
        if (saving_.load() || (getNormalised(kOverload) == norm && shown_ == norm)) return;
        setNormalised(kOverload, norm);
        shown_ = norm;
        notifyHostParameterChanged(kOverload);
    }

    mmz::Engine engine_;
    std::atomic<double> pendingFs_{ 0.0 };
    std::atomic<bool> resetPending_{ false };
    bool ready_ = false;
    float scratch_[kScratch] = {};
    std::atomic<bool> over_{ false };

    float shown_ = -1.0f;                                          // screen thread only
    std::thread screen_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::atomic<bool> quit_{ false }, quiet_{ true }, saving_{ false };
};

// Entry: GC_PLUGIN_ENTRY's (gc_preset_report.h), plus the screen thread: started once the plugin object is completely built,
// stopped on effClose before it is deleted. The two display values stay out of the saved project: it is put to rest
// before a state is written, so the same settings always give the same file.
namespace {
VstIntPtr mementozDispatcher(AEffect* e, VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float opt)
{
    if (opcode == effClose && e != nullptr && e->object != nullptr)
        static_cast<Mementoz*>(static_cast<mpc::Plugin*>(e->object))->stopScreen();
    if (opcode == effGetChunk && e != nullptr && e->object != nullptr)
    {
        Mementoz* p = static_cast<Mementoz*>(static_cast<mpc::Plugin*>(e->object));
        p->restDisplay(true);
        const VstIntPtr r = gc::PresetReporting<Mementoz>::dispatcher(e, opcode, index, value, ptr, opt);
        p->restDisplay(false);
        return r;
    }
    return gc::PresetReporting<Mementoz>::dispatcher(e, opcode, index, value, ptr, opt);
}
}  // namespace

extern "C" MPC_EXPORT AEffect* VSTPluginMain(audioMasterCallback host)
{
    AEffect* e = gc::PresetReporting<Mementoz>::create(host);
    if (e == nullptr) return nullptr;
    e->dispatcher = &mementozDispatcher;
    if (e->object != nullptr) static_cast<Mementoz*>(static_cast<mpc::Plugin*>(e->object))->startScreen();
    return e;
}
#if defined(__APPLE__)
extern "C" MPC_EXPORT AEffect* main_macho(audioMasterCallback host) { return VSTPluginMain(host); }
#endif
