/// test_active_latch.cpp — latched "active" state for units that never answer 0x06.
/// Deps: heatpump_profile_protocol.h (production HeatPumpProtocol::latched_operating_action)
///
/// The HEAT replay is the sequence observed on a real ducted air handler on 2026-12-01.
#include <gtest/gtest.h>
#include <cmath>
#include "heatpump_profile_protocol.h"

using esphome::cn105::HeatPumpProtocol;
using Dir = HeatPumpProtocol::ActionDirection;
using ActiveLatch = HeatPumpProtocol::ActiveLatch;
using namespace esphome::climate;

namespace {
constexpr float NaN = std::nanf("");

ClimateAction step(ActiveLatch& latch, Dir dir, const char* stage, const char* sub, float room, float sp,
                   bool operating = false) {
    const ClimateAction active = dir == Dir::COOL ? CLIMATE_ACTION_COOLING : CLIMATE_ACTION_HEATING;
    return HeatPumpProtocol::latched_operating_action(latch, dir, operating, stage, sub, room, sp, active);
}
}  // namespace

TEST(ActiveLatch, HeatReplayFromRealUnit) {
    ActiveLatch l;
    // Heat satisfied (setpoint 18, room 20): fan circulation only.
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "NORMAL", 20, 18), CLIMATE_ACTION_IDLE);
    EXPECT_EQ(step(l, Dir::HEAT, "GENTLE", "NORMAL", 20, 18), CLIMATE_ACTION_IDLE);
    EXPECT_EQ(step(l, Dir::HEAT, "IDLE", "NORMAL", 20, 18), CLIMATE_ACTION_IDLE);
    // Setpoint raised to 22: stage still LOW, but demand is 2 C.
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "NORMAL", 20, 22), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "PREHEAT", 20, 22), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::HEAT, "GENTLE", "PREHEAT", 20, 22), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::HEAT, "MEDIUM", "PREHEAT", 20, 22), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::HEAT, "MEDIUM", "NORMAL", 20, 22), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "NORMAL", 20, 22), CLIMATE_ACTION_HEATING);
    // Defrost: stage IDLE and sub DEFROST in one packet must not clear the latch.
    EXPECT_EQ(step(l, Dir::HEAT, "IDLE", "DEFROST", 20, 22), CLIMATE_ACTION_HEATING);
    EXPECT_TRUE(l.active);
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "DEFROST", 20, 22), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "NORMAL", 20, 22), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "PREHEAT", 20, 22), CLIMATE_ACTION_HEATING);
    // Setpoint 19, room 19: no demand, still mid-cycle.
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "PREHEAT", 19, 19), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::HEAT, "GENTLE", "PREHEAT", 19, 19), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::HEAT, "GENTLE", "NORMAL", 19, 19), CLIMATE_ACTION_HEATING);
}

TEST(ActiveLatch, IdleStageClearsLatchUnlessDefrost) {
    ActiveLatch l;
    EXPECT_EQ(step(l, Dir::HEAT, "MEDIUM", "NORMAL", 20, 20), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::HEAT, "IDLE", "NORMAL", 20, 20), CLIMATE_ACTION_IDLE);
    EXPECT_FALSE(l.active);
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "NORMAL", 20, 20), CLIMATE_ACTION_IDLE);  // stays off
}

TEST(ActiveLatch, OvershootClearsLatch) {
    ActiveLatch l;
    EXPECT_EQ(step(l, Dir::HEAT, "HIGH", "NORMAL", 20, 22), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "NORMAL", 22.5f, 22), CLIMATE_ACTION_HEATING);  // 0.5 over: hysteresis
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "NORMAL", 23, 22), CLIMATE_ACTION_IDLE);        // 1.0 over: off
}

TEST(ActiveLatch, EnterMarginBoundary) {
    ActiveLatch l;
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "NORMAL", 20.5f, 21), CLIMATE_ACTION_IDLE);
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "NORMAL", 20, 21), CLIMATE_ACTION_HEATING);
}

TEST(ActiveLatch, WarmupLatchesHeatOnly) {
    ActiveLatch h;
    EXPECT_EQ(step(h, Dir::HEAT, "LOW", "WARMUP", 20, 20), CLIMATE_ACTION_HEATING);
    ActiveLatch c;
    EXPECT_EQ(step(c, Dir::COOL, "LOW", "WARMUP", 20, 20), CLIMATE_ACTION_IDLE);
    EXPECT_EQ(step(c, Dir::COOL, "LOW", "PREHEAT", 20, 20), CLIMATE_ACTION_IDLE);
}

TEST(ActiveLatch, PreheatBeatsIdleStageInHeat) {
    ActiveLatch h;
    EXPECT_EQ(step(h, Dir::HEAT, "IDLE", "PREHEAT", 20, 22), CLIMATE_ACTION_HEATING);
    ActiveLatch w;
    EXPECT_EQ(step(w, Dir::HEAT, "IDLE", "WARMUP", 20, 22), CLIMATE_ACTION_HEATING);
    ActiveLatch c;
    EXPECT_EQ(step(c, Dir::COOL, "IDLE", "PREHEAT", 20, 22), CLIMATE_ACTION_IDLE);
}

TEST(ActiveLatch, CertainSignalsBeatOvershoot) {
    ActiveLatch m;
    EXPECT_EQ(step(m, Dir::HEAT, "MEDIUM", "NORMAL", 24, 22), CLIMATE_ACTION_HEATING);  // demand -2
    ActiveLatch p;
    EXPECT_EQ(step(p, Dir::HEAT, "LOW", "PREHEAT", 24, 22), CLIMATE_ACTION_HEATING);
    ActiveLatch l;
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "NORMAL", 24, 22), CLIMATE_ACTION_IDLE);  // demand -2, nothing certain
}

TEST(ActiveLatch, HighStagesLatchOn) {
    for (const char* stage : {"MEDIUM", "MODERATE", "HIGH", "DIFFUSE"}) {
        SCOPED_TRACE(stage);
        ActiveLatch l;
        EXPECT_EQ(step(l, Dir::COOL, stage, "NORMAL", 22, 22), CLIMATE_ACTION_COOLING);
    }
    for (const char* stage : {"LOW", "GENTLE"}) {
        SCOPED_TRACE(stage);
        ActiveLatch l;
        EXPECT_EQ(step(l, Dir::COOL, stage, "NORMAL", 22, 22), CLIMATE_ACTION_IDLE);
    }
}

TEST(ActiveLatch, CoolSymmetric) {
    ActiveLatch l;
    EXPECT_EQ(step(l, Dir::COOL, "LOW", "NORMAL", 22, 24), CLIMATE_ACTION_IDLE);  // room below setpoint
    EXPECT_EQ(step(l, Dir::COOL, "LOW", "NORMAL", 25, 24), CLIMATE_ACTION_COOLING);  // demand 1
    EXPECT_EQ(step(l, Dir::COOL, "GENTLE", "NORMAL", 24, 24), CLIMATE_ACTION_COOLING);  // held
    EXPECT_EQ(step(l, Dir::COOL, "GENTLE", "NORMAL", 23.5f, 24), CLIMATE_ACTION_COOLING);
    EXPECT_EQ(step(l, Dir::COOL, "GENTLE", "NORMAL", 23, 24), CLIMATE_ACTION_IDLE);  // overshoot 1
    EXPECT_EQ(step(l, Dir::COOL, "MEDIUM", "NORMAL", 24, 24), CLIMATE_ACTION_COOLING);
    EXPECT_EQ(step(l, Dir::COOL, "IDLE", "NORMAL", 24, 24), CLIMATE_ACTION_IDLE);
}

TEST(ActiveLatch, DirectionChangeResetsLatch) {
    ActiveLatch l;
    EXPECT_EQ(step(l, Dir::HEAT, "HIGH", "NORMAL", 20, 22), CLIMATE_ACTION_HEATING);
    // Same borderline packet, now cooling: previous heat latch must not carry over.
    EXPECT_EQ(step(l, Dir::COOL, "LOW", "NORMAL", 22, 22), CLIMATE_ACTION_IDLE);
    EXPECT_EQ(l.direction, Dir::COOL);
}

TEST(ActiveLatch, NoDirectionResetsLatch) {
    ActiveLatch l;
    EXPECT_EQ(step(l, Dir::HEAT, "HIGH", "NORMAL", 20, 22), CLIMATE_ACTION_HEATING);
    l = HeatPumpProtocol::next_active_latch(l, Dir::NONE, "HIGH", "NORMAL", 20, 22);
    EXPECT_FALSE(l.active);
    EXPECT_EQ(step(l, Dir::HEAT, "LOW", "NORMAL", 21, 21), CLIMATE_ACTION_IDLE);
}

TEST(ActiveLatch, NanTemperaturesGiveNoTemperatureEvidence) {
    ActiveLatch a;
    EXPECT_EQ(step(a, Dir::HEAT, "LOW", "NORMAL", NaN, 22), CLIMATE_ACTION_IDLE);
    ActiveLatch b;
    EXPECT_EQ(step(b, Dir::HEAT, "LOW", "NORMAL", 20, NaN), CLIMATE_ACTION_IDLE);
    // Other rules still apply with NaN temperatures.
    EXPECT_EQ(step(b, Dir::HEAT, "MEDIUM", "NORMAL", NaN, NaN), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(b, Dir::HEAT, "LOW", "NORMAL", NaN, NaN), CLIMATE_ACTION_HEATING);  // held
    EXPECT_EQ(step(b, Dir::HEAT, "IDLE", "NORMAL", NaN, NaN), CLIMATE_ACTION_IDLE);
    ActiveLatch c;
    EXPECT_EQ(step(c, Dir::HEAT, "LOW", "PREHEAT", NaN, NaN), CLIMATE_ACTION_HEATING);
}

TEST(ActiveLatch, OperatingTrueIsAlwaysActive) {
    ActiveLatch l;
    EXPECT_EQ(step(l, Dir::HEAT, "IDLE", "NORMAL", 25, 18, true), CLIMATE_ACTION_HEATING);
    EXPECT_EQ(step(l, Dir::COOL, "LOW", "NORMAL", 18, 25, true), CLIMATE_ACTION_COOLING);
    EXPECT_EQ(step(l, Dir::HEAT, nullptr, nullptr, NaN, NaN, true), CLIMATE_ACTION_HEATING);
}

TEST(ActiveLatch, NullStageAndSubModeAreSafe) {
    ActiveLatch l;
    EXPECT_EQ(step(l, Dir::HEAT, nullptr, nullptr, 20, 22), CLIMATE_ACTION_IDLE);
}
