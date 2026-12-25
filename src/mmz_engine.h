// mmz_engine.h - Mementoz DSP: an analog bucket-brigade delay with chorus / vibrato.
//
// SPDX-License-Identifier: MIT
//
// Header-only and free of the plugin framework (tests/dsp_test.cpp drives it directly). The analog parts (bucket chain,
// compander, filters) are in src/bbd.h, copied from our Relapse.
//
// Signal flow (the whole machine, not a delay with a filter on it):
//
//   in L/R --> LEVEL preamp (4x oversampled op-amp: clean, then sweet asymmetric clip, lights OVERLOAD) --+--------------------> DRY (stereo)
//                                                                                        |                        |
//     +--------------------------------- FEEDBACK <--------------------+                 v                        |
//     |                                                                |        mono + feedback                   |
//     +-------------------------------------------------------------------------> low cut -> COMPRESS 2:1          |
//                                                                      |          -> anti-alias (3.6 k, 6 k)       |
//                                                                      |          -> bucket headroom              |
//                                                                      |          -> TWO 4096-STAGE CHIPS (one    |
//                                                                      |             clock, LFO = chorus/vibrato) |
//                                                                      |          -> reconstruction -> EXPAND 1:2  |
//                                                                      +--------- -> DC block -> Tone ------> WET --+--> BLEND
//
//   * DELAY sets the bucket clock: delay = 4096 / clock (8192 stages, two-phase), 77 kHz..7.4 kHz = 53..550 ms.
//     Turning it re-times what is already in the chips, so the repeats bend in pitch (the clock is slewed).
//   * Every repeat goes the whole way round again: darker (the filters), softer, the compander breathing on the tail.
//   * Long halves nothing: it doubles the chain to four chips (up to 1.1 s) and adds one more low-pass: darker.
//   * Runaway pushes the loop gain past unity while held and lets it fall back after.

#pragma once

#include "bbd.h"
#include "oversample.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace mmz {

constexpr int kBuckets = 4096;                 // two 4096-stage chips, two-phase clock
constexpr int kMaxBuckets = 2 * kBuckets;      // Long: four chips
constexpr int kCtl = 16;
constexpr float kMinSec = 0.053f, kMaxSec = 0.550f;
constexpr int kSpreadLen = 2048;

// DELAY knob 0..1 -> seconds (the timing resistor is linear: so is the delay).
inline float delaySec(float k, bool longer) { return (kMinSec + (kMaxSec - kMinSec) * std::clamp(k, 0.0f, 1.0f)) * (longer ? 2.0f : 1.0f); }
// Chorus / Vibrato knob 0..1 -> LFO Hz (slow chorus .. fast vibrato).
inline float lfoHz(float k) { return 0.6f * exp2f_fast(3.3219281f * std::clamp(k, 0.0f, 1.0f)); }
// LEVEL knob 0..1 -> preamp gain in dB: unity at 0.4, +21 dB at the top.
inline float levelDb(float k) { return k < 0.4f ? (k - 0.4f) * 50.0f : (k - 0.4f) * 35.0f; }
// Synced delays outside the chips' range are folded by octaves.
inline float foldDelay(double sec, bool longer)
{
    const double lo = kMinSec, hi = kMaxSec * (longer ? 2.0 : 1.0);
    for (int i = 0; i < 12 && sec > hi * 1.0005; ++i) sec *= 0.5;
    for (int i = 0; i < 12 && sec < lo; ++i) sec *= 2.0;
    return (float)std::clamp(sec, lo, hi);
}

// A soft clip with unequal knees: straight up to the knee, then it rounds off towards the rails. Used for the preamp's
// op-amp and for the headroom of the buckets. Anti-aliased (first-order antiderivative) on the clipped part only, so the
// straight part stays perfectly flat.
struct Clip
{
    float kp, kn, sp, sn;           // knees and the room above them
    float x1 = 0.0f, f1 = 0.0f;
    Clip(float kpos, float kneg, float spos, float sneg) : kp(kpos), kn(kneg), sp(spos), sn(sneg) {}
    void reset() { x1 = f1 = 0.0f; }
    float residual(float x) const   // clip(x) - x
    {
        if (x > kp) { const float u = (x - kp) / sp; return kp + sp * u / std::sqrt(1.0f + u * u) - x; }
        if (x < -kn) { const float u = (-x - kn) / sn; return -(kn + sn * u / std::sqrt(1.0f + u * u)) - x; }
        return 0.0f;
    }
    float integral(float x) const   // of residual()
    {
        if (x > kp) { const float d = x - kp, u = d / sp; return sp * sp * (std::sqrt(1.0f + u * u) - 1.0f) - 0.5f * d * d; }
        if (x < -kn) { const float d = -x - kn, u = d / sn; return sn * sn * (std::sqrt(1.0f + u * u) - 1.0f) - 0.5f * d * d; }
        return 0.0f;
    }
    float run(float x)
    {
        const float f = integral(x);
        const float d = x - x1;
        const float r = std::fabs(d) > 2e-3f ? (f - f1) / d : residual(0.5f * (x + x1));
        x1 = x; f1 = f;
        return x + r;
    }
};

constexpr float kKneeP = 0.46f, kKneeN = 0.40f;       // the preamp's knees: above them OVERLOAD lights

struct Settings
{
    float outputDb = 0.0f;
    float blend = 0.45f, level = 0.4f, feedback = 0.38f, rate = 0.0f, depth = 0.25f, delay = 0.5f;   // 0..1
    bool engage = true, longer = false, tails = false, runaway = false;
    double syncSec = 0.0;          // > 0: the MPC's tempo sets the delay
    float tone = 0.5f, duck = 0.0f, spread = 0.0f, age = 0.15f, hiss = 0.2f, lowCut = 0.0f;
    // BENT (none of it runs while bend is false)
    bool bend = false;
    float bFinger = 0.0f, bLeak = 0.0f, bStarve = 0.0f, bBias = 0.0f, bBleed = 0.0f, bPump = 0.0f;
    int chips = 0;                 // 0 stock, 1 tap between the chips, 2 feedback from between the chips
};

class Engine
{
public:
    void prepare(double sampleRate)
    {
        fresh_ = true;
        fs_ = sampleRate > 1000.0 ? (float)sampleRate : 44100.0f;
        comp_.prepare(fs_);
        c1_.design(0.01); c2_.design(0.24);          // steep first stage: nothing above 23 kHz folds back
        preDc_[0].set(7.0f, fs_); preDc_[1].set(7.0f, fs_);
        comp_.floorLvl = 0.0012f;             // the compressor runs out of gain about 40 dB down: no spikes on quiet onsets
        dc_.set(28.0f, fs_);
        aa1_.set(3600.0f, 1.126f, fs_); aa2_.set(6000.0f, 0.60f, fs_); rc_.set(6000.0f, 0.77f, fs_);
        longLp_.setHz(3800.0f, fs_);
        fbLp_.setHz(2700.0f, fs_);
        clockSlew_.setTime(0.070f, fs_ / kCtl);
        envIn_.setTime(0.004f, fs_); envRel_ = 1.0f - std::exp(-1.0f / (0.25f * fs_));
        smooth_ = 1.0f - std::exp(-1.0f / (0.012f * fs_));
        runUp_ = 1.0f - std::exp(-(float)kCtl / (0.45f * fs_));
        runDown_ = 1.0f - std::exp(-(float)kCtl / (0.70f * fs_));
        reset();
    }

    void reset()
    {
        line_.reset();
        aa1_.reset(); aa2_.reset(); rc_.reset(); longLp_.reset(); fbLp_.reset(); clockSlew_.reset(); envIn_.reset(); toneLp_.reset(); toneHp_.reset(); dc_.reset(); lowCut_.reset(); ageLp_.reset();
        comp_.reset(); pre_[0].reset(); pre_[1].reset(); os_[0].reset(); os_[1].reset(); preDc_[0].reset(); preDc_[1].reset(); bucketClip_.reset();
        std::memset(spreadBuf_, 0, sizeof spreadBuf_);
        spreadW_ = 0; ctl_ = 0; lfo_ = 0.0f; ratio_ = ratioStep_ = 0.0f; fb_ = 0.0f;
        duckEnv_ = 0.0f; run_ = 0.0f; overload_ = 0; quietN_ = 0; chainDip_ = 1.0f; buckets_ = 0;
        rng_ = Rng{}; brng_ = Rng{ 0x7F4A7C15u };
        jit_ = walk_ = hum_ = sag_ = envSlow_ = tapEnv_ = 0.0f;
        brngAge_ = Rng{ 0x1234567u };
        first_ = true;
    }

    bool overload() const { return overload_ > 0; }

    void process(const Settings& s, const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        const float fx = s.engage ? 1.0f : 0.0f;
        if (fresh_) { xf_ = fx; fresh_ = false; }
        // Off without tails, and faded out: straight wire, and the chips are emptied once.
        if (!s.engage && !s.tails && xf_ <= 0.0f)
        {
            if (!cleared_) { reset(); cleared_ = true; }
            if (outL != inL) std::memcpy(outL, inL, (size_t)n * sizeof(float));
            if (outR != inR) std::memcpy(outR, inR, (size_t)n * sizeof(float));
            return;
        }
        cleared_ = false;
        int done = 0;
        while (done < n)
        {
            if (ctl_ == 0) control(s);
            const int m = std::min(n - done, kCtl - ctl_);
            block(s, inL + done, inR + done, outL + done, outR + done, m);
            done += m;
            ctl_ = (ctl_ + m) % kCtl;
        }
        if (overload_ > 0) overload_ = std::max(0, overload_ - n);
    }

private:
    void control(const Settings& s)
    {
        // the chain: 2 or 4 chips. The wet path dips while they are switched.
        const int want = s.longer ? kMaxBuckets : kBuckets;
        if (buckets_ == 0) { buckets_ = want; line_.setBuckets(buckets_); }
        if (want != buckets_)
        {
            chainDip_ -= 0.015f;
            if (chainDip_ <= 0.0f) { chainDip_ = 0.0f; buckets_ = want; line_.setBuckets(buckets_); clockSlew_.reset(clockTarget(s)); }
        }
        else if (chainDip_ < 1.0f) chainDip_ = std::min(1.0f, chainDip_ + 0.008f);
        line_.setTap(buckets_ / 2);

        const float target = clockTarget(s);
        if (first_) clockSlew_.reset(target);
        const float base = clockSlew_.run(target);             // clock in chain-lengths per second
        // the LFO on the clock
        const float hz = lfoHz(s.rate);
        lfo_ += hz * kCtl / fs_;
        if (lfo_ >= 1.0f) lfo_ -= 1.0f;
        const float tri = lfo_ < 0.5f ? 4.0f * lfo_ - 1.0f : 3.0f - 4.0f * lfo_;
        const float wave = tri * (1.5f - 0.5f * tri * tri);    // rounded triangle
        const float d = std::clamp(s.depth, 0.0f, 1.0f);
        const float swing = d * (0.4f + 0.6f * d) * (0.11f - 0.078f * s.rate);
        float mod = 1.0f + swing * wave;
        // age: the clock is not quite steady
        jit_ += 0.02f * (brngAge_.next() - jit_);
        mod += 0.006f * s.age * jit_;
        if (s.bend && s.bFinger > 0.0f)
        {
            walk_ += 0.004f * (brng_.next() - walk_ * 0.2f);
            walk_ = std::clamp(walk_, -1.0f, 1.0f);
            hum_ += 50.0f * kCtl / fs_; if (hum_ >= 1.0f) hum_ -= 1.0f;
            mod += s.bFinger * (0.35f * walk_ + 0.06f * (hum_ < 0.5f ? 4.0f * hum_ - 1.0f : 3.0f - 4.0f * hum_) + 0.09f * envSlow_);
        }
        const float r = std::clamp(base * std::max(0.4f, mod) * (float)buckets_ / fs_, 0.01f, 8.0f);
        if (first_) ratio_ = r;
        ratioStep_ = (r - ratio_) / kCtl;

        // gains
        gPreT_ = std::pow(10.0f, levelDb(s.level) * 0.05f);
        // past the knee the makeup comes down: the filtered, clipped wave overshoots and needs the room
        gPostT_ = std::pow(10.0f, -0.5f * std::max(0.0f, s.level - 0.6f));
        outT_ = std::pow(10.0f, s.outputDb * 0.05f);
        const float b = std::clamp(s.blend, 0.0f, 1.0f);
        gDryT_ = b >= 1.0f ? 0.0f : std::cos(1.5707963f * b);
        // many repeats stack up, and the side line adds to each channel: take that level back off the wet leg
        const float stack = 1.0f - 0.55f * std::max(0.0f, std::min(s.feedback, 0.8f) - 0.3f);
        gWetT_ = std::sin(1.5707963f * b) * stack / std::sqrt(1.0f + 0.3f * s.spread * s.spread);
        // feedback: unity round the loop near 0.8 at long delays, sooner at short ones; a hotter Level pushes a little more
        float g = std::clamp(s.feedback, 0.0f, 1.0f) * 1.52f * (0.94f + 0.15f * s.level);
        if (!s.engage) g = std::min(g, 0.9f);
        run_ += ((s.runaway && s.engage ? 1.0f : 0.0f) - run_) * (s.runaway ? runUp_ : runDown_);
        if (!s.runaway && run_ < 1e-4f) run_ = 0.0f;
        gFbT_ = g + run_ * std::max(0.0f, 1.8f - g);
        // tone: below the middle the repeats close up, above it the top of them is lifted
        const float t = std::clamp(s.tone, 0.0f, 1.0f);
        if (t < 0.5f || first_) toneLp_.setHz(t < 0.5f ? 500.0f * exp2f_fast(10.6f * t) : 18000.0f, fs_);      // above the middle it keeps its last corner while it fades out
        toneOn_ = t < 0.5f ? std::min(1.0f, (0.5f - t) * 8.0f) : 0.0f;
        toneBoost_ = t > 0.5f ? (t - 0.5f) * 1.6f : 0.0f;
        toneHp_.setHz(1800.0f, fs_);
        lowCut_.set(30.0f * exp2f_fast(4.0f * s.lowCut), fs_);
        ageLp_.setHz(14000.0f * exp2f_fast(-2.6f * s.age), fs_);
        head_ = 0.62f - 0.14f * s.age;
        hissAmp_ = 0.0001f + 0.0075f * s.hiss * s.hiss + 0.0015f * s.age;
        leak_ = 0.006f * s.age * s.age;
        if (s.bend) { leak_ += 0.5f * s.bLeak * s.bLeak; }
        comp_.mismatch = 1.0f;
        comp_.setExpanderTime(s.bend && s.bPump > 0.0f ? 0.010f + 0.25f * s.bPump * s.bPump : 0.010f, fs_);
        if (s.bend) comp_.mismatch = 1.0f + 0.12f * s.bPump;
        if (first_) { gPre_ = gPreT_; gPost_ = gPostT_; gDry_ = gDryT_; gWet_ = gWetT_; gFb_ = gFbT_; out_ = outT_; duck_ = s.duck; spread_ = s.spread; toneA_ = toneOn_; toneB_ = toneBoost_; }
        first_ = false;
    }

    float clockTarget(const Settings& s) const
    {
        const bool lg = buckets_ == kMaxBuckets;
        const float sec = s.syncSec > 0.0 ? foldDelay(s.syncSec, lg) : delaySec(s.delay, lg);
        return 1.0f / sec;
    }

    void block(const Settings& s, const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        const float fx = s.engage ? 1.0f : 0.0f;
        const float xfStep = 1.0f / (0.012f * fs_);
        const int spreadD = std::min(kSpreadLen - 1, (int)(0.0135f * fs_));
        for (int i = 0; i < n; ++i)
        {
            const float l = inL[i], r = inR[i];
            xf_ = fx > xf_ ? std::min(fx, xf_ + xfStep) : std::max(fx, xf_ - xfStep);
            gPre_ += smooth_ * (gPreT_ - gPre_); gPost_ += smooth_ * (gPostT_ - gPost_); gDry_ += smooth_ * (gDryT_ - gDry_); gWet_ += smooth_ * (gWetT_ - gWet_);
            gFb_ += smooth_ * (gFbT_ - gFb_); out_ += smooth_ * (outT_ - out_); duck_ += smooth_ * (s.duck - duck_);
            spread_ += smooth_ * (s.spread - spread_);
            ratio_ += ratioStep_;

            // the preamp
            const float hl = l * gPre_, hr = r * gPre_;
            if (hl > kKneeP || hr > kKneeP || hl < -kKneeN || hr < -kKneeN) overload_ = (int)(0.12f * fs_) + n;
            const float pl = gPost_ * preamp(0, hl), pr = gPost_ * preamp(1, hr);
            const float mono = 0.5f * (pl + pr);

            const float a = std::fabs(mono);
            duckEnv_ += (a > duckEnv_ ? envIn_.a : envRel_) * (a - duckEnv_);

            // into the delay (nothing new goes in while bypassed with tails)
            float x = lowCut_.run(mono * xf_ + fb_ * chainDip_);
            float c = comp_.compress(x);
            c = aa2_.run(aa1_.run(c));
            c += hissAmp_ * rng_.next();
            if (s.bend)
            {
                envSlow_ += 0.0004f * (std::fabs(c) - envSlow_);
                if (s.bBias > 0.0f) c = c + 0.45f * s.bBias * (std::max(c, -0.04f) - c) + 0.25f * s.bBias * std::fabs(c) * c / (head_);
            }
            float room = head_;
            if (s.bend && s.bStarve > 0.0f)
            {
                sag_ += 0.0008f * (std::fabs(c) - sag_);
                room = head_ * std::max(0.04f, 1.0f - s.bStarve * (0.85f + 3.0f * sag_));
            }
            // bucket headroom: a soft clip, anti-aliased on the clipped part only
            c = room * bucketClip_.run(c / room);
            float tap = 0.0f;
            float y = line_.run(c, ratio_, &tap, leak_);
            if (s.bend && s.chips == 1) y = 0.6f * y + 0.38f * tap;
            y = rc_.run(y);
            const float lg = longLp_.run(y);
            if (buckets_ == kMaxBuckets) y = lg;
            y = comp_.expand(y);
            y = dc_.run(y);
            toneA_ += smooth_ * (toneOn_ - toneA_); toneB_ += smooth_ * (toneBoost_ - toneB_);
            y += toneA_ * (toneLp_.run(y) - y);
            y += toneB_ * (y - toneHp_.run(y));
            y = ageLp_.run(y);
            float back = y;
            if (s.bend && s.chips == 2) back = comp_.envE > 0.0f ? rcTap(tap) : 0.0f;
            fb_ = 0.62f * softClip(fbLp_.run(back) * gFb_ / 0.62f);

            float wet = y * chainDip_;
            wet *= 1.0f - duck_ * 0.92f * std::min(1.0f, duckEnv_ * 12.0f);
            if (s.bend && s.bBleed > 0.0f)
            {
                const float ph = line_.clockPhase();
                wet += 0.05f * s.bBleed * s.bBleed * (ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph) * (0.25f + std::min(1.0f, comp_.envE * 8.0f));
            }

            // a second line a little behind, added to one side and taken from the other: it cancels in mono
            spreadBuf_[spreadW_] = wet;
            const float side = spread_ * 0.75f * spreadBuf_[(spreadW_ - spreadD) & (kSpreadLen - 1)];
            spreadW_ = (spreadW_ + 1) & (kSpreadLen - 1);

            const float wl = gWet_ * (wet + side), wr = gWet_ * (wet - side);
            if (!s.engage && s.tails && xf_ <= 0.0f)
            {
                // bypassed with tails: the dry signal is untouched, the echoes die away on top of it
                quietN_ = std::fabs(wet) < 2e-4f && std::fabs(fb_) < 2e-4f ? quietN_ + 1 : 0;
                const bool silent = quietN_ > (int)(1.3f * fs_);
                outL[i] = silent ? l : l + limit(wl * out_);
                outR[i] = silent ? r : r + limit(wr * out_);
                continue;
            }
            const float eL = limit((gDry_ * pl + wl) * out_), eR = limit((gDry_ * pr + wr) * out_);
            if (xf_ >= 1.0f) { outL[i] = eL; outR[i] = eR; }
            else
            {
                const float tl = s.tails ? wl * out_ : 0.0f, tr = s.tails ? wr * out_ : 0.0f;
                outL[i] = l + xf_ * (eL - l) + (1.0f - xf_) * tl;
                outR[i] = r + xf_ * (eR - r) + (1.0f - xf_) * tr;
            }
        }
    }

    // the Level stage at four times the rate, so what its clipping makes above the band is filtered off, not folded back
    float preamp(int ch, float x)
    {
        float u[4];
        os_[ch].up(c1_.c, c2_.c, x, u, 4);
        for (float& v : u) v = pre_[ch].run(v);
        return preDc_[ch].run(os_[ch].down(c1_.c, c2_.c, u, 4));
    }

    // The output buffer's rails. High up on purpose: the Level stage's filtered clip overshoots its ceiling a little, and
    // bending those overshoots here, at the plain sample rate, would alias.
    static float limit(float x)
    {
        const float a = std::fabs(x);
        if (a <= 0.93f) return x;
        const float v = (a - 0.93f) / 0.06f;
        return std::copysign(0.93f + 0.06f * v / (1.0f + v), x);
    }

    float rcTap(float t) { tapEnv_ += 0.0023f * (std::fabs(t) - tapEnv_); return t * std::min(tapEnv_ / comp_.ref, 8.0f); }

    float fs_ = 44100.0f;
    Bbd<kMaxBuckets> line_;
    Compander comp_;
    Lpf2 aa1_, aa2_, rc_;
    OnePole longLp_, fbLp_, toneLp_, toneHp_, ageLp_, clockSlew_, envIn_;
    Hpf1 dc_, lowCut_;
    Clip pre_[2] = { { kKneeP, kKneeN, 0.29f, 0.33f }, { kKneeP, kKneeN, 0.29f, 0.33f } };
    Resampler os_[2];
    HalfBandCoefs<kN1> c1_;
    HalfBandCoefs<kN2> c2_;
    Hpf1 preDc_[2];
    Clip bucketClip_{ 0.5f, 0.5f, 0.5f, 0.5f };
    Rng rng_, brng_{ 0x7F4A7C15u }, brngAge_{ 0x1234567u };
    float spreadBuf_[kSpreadLen] = {};
    int spreadW_ = 0, ctl_ = 0, buckets_ = 0, overload_ = 0, quietN_ = 0;
    float lfo_ = 0.0f, ratio_ = 0.0f, ratioStep_ = 0.0f, fb_ = 0.0f;
    float smooth_ = 0.0f, envRel_ = 0.0f, runUp_ = 0.0f, runDown_ = 0.0f, run_ = 0.0f, duckEnv_ = 0.0f, envSlow_ = 0.0f, tapEnv_ = 0.0f;
    float gPost_ = 1.0f, gPostT_ = 1.0f;
    float gPre_ = 1.0f, gPreT_ = 1.0f, gDry_ = 0.8f, gDryT_ = 0.8f, gWet_ = 0.6f, gWetT_ = 0.6f, gFb_ = 0.4f, gFbT_ = 0.4f;
    float out_ = 1.0f, outT_ = 1.0f, duck_ = 0.0f, spread_ = 0.0f, xf_ = 1.0f, chainDip_ = 1.0f;
    float toneA_ = 0.0f, toneB_ = 0.0f, toneOn_ = 0.0f, toneBoost_ = 0.0f, head_ = 0.6f, hissAmp_ = 0.0f, leak_ = 0.0f, jit_ = 0.0f, walk_ = 0.0f, hum_ = 0.0f, sag_ = 0.0f;
    bool first_ = true, fresh_ = true, cleared_ = false;
};

}  // namespace mmz
