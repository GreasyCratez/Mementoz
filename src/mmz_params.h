// mmz_params.h - Mementoz's parameter list.
//
// SPDX-License-Identifier: MIT
//
// PARAMETER ORDER IS FROZEN once released (saved projects, the skin and Q-Links depend on it). Only ever append.
// Order: 0 = Output (ours, a harmless trim), the six face knobs in panel order, the footswitch, our deck, the eight
// BENT parameters. After them comes one read-only value for the OVERLOAD lamp: nothing in the sound reads it.

#pragma once

namespace mmp {

enum P
{
    kOutput,                                                       // 0: output trim, dB
    kBlend, kLevel, kFeedback, kChVib, kDepth, kDelay,             // the face, left to right
    kEngage,                                                       // the footswitch
    kSync, kDivision, kLong, kTone, kDuck, kSpread, kTails, kRunaway, kAge, kHiss, kLowCut,     // ours
    kBFinger, kBLeak, kBStarve, kBBias, kBBleed, kBPump, kBChips, kBend,                        // BENT
    kNumUser,
    kOverload = kNumUser,                                          // read-only, for the screen
    kNumParams
};

constexpr int kNumDivs = 11;
constexpr const char* kDivName[kNumDivs] = { "1/1", "1/2", "1/4D", "1/4", "1/4T", "1/8D", "1/8", "1/8T", "1/16D", "1/16", "1/16T" };
constexpr double kDivQuarters[kNumDivs] = { 4.0, 2.0, 1.5, 1.0, 2.0 / 3.0, 0.75, 0.5, 1.0 / 3.0, 0.375, 0.25, 1.0 / 6.0 };

}  // namespace mmp
