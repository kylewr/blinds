#pragma once

#include "stall_guard.h"

namespace {

struct StallDiagnostics {
  bool connected = true;
  bool faultLatched = false;
  bool hasSample = true;
  std::uint32_t driverStatus = 0x40000000U;
  std::uint8_t globalStatus = 0;
  std::uint32_t gconf = 0;
  std::uint32_t tstep = 100;
  std::uint32_t coolThreshold = 200;
  std::uint32_t stealthThreshold = 50;
  std::uint8_t stallThreshold = 100;
  std::uint16_t stallResult = 300;
};

void test_stall_threshold_boundaries_and_warning_band() {
  StallDiagnostics d;
  auto status = stallGuardStatus(d, true, true, true, true, 0);
  TEST_ASSERT_EQUAL_STRING("clear", status.mode);
  TEST_ASSERT_TRUE(status.loadValid);
  d.stallResult = 240;
  TEST_ASSERT_EQUAL_STRING("near_stall", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.stallResult = 241;
  TEST_ASSERT_EQUAL_STRING("clear", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.stallResult = 200;
  TEST_ASSERT_EQUAL_STRING("stall", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.stallResult = 0;
  TEST_ASSERT_EQUAL_STRING("stall", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.stallThreshold = 1;
  d.stallResult = 12;
  TEST_ASSERT_EQUAL_STRING("near_stall", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.stallResult = 13;
  TEST_ASSERT_EQUAL_STRING("clear", stallGuardStatus(d, true, true, true, true, 0).mode);
}

void test_stall_data_health_and_fault_priority() {
  StallDiagnostics d;
  d.connected = false;
  TEST_ASSERT_EQUAL_STRING("uart_offline", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.faultLatched = true;
  TEST_ASSERT_EQUAL_STRING("uart_fault", stallGuardStatus(d, false, false, false, false, 0).mode);
  d = StallDiagnostics{};
  TEST_ASSERT_FALSE(stallGuardStatus(d, true, true, true, true, 1501).loadValid);
  TEST_ASSERT_EQUAL_STRING("stale", stallGuardStatus(d, true, true, true, true, 1501).mode);
  TEST_ASSERT_EQUAL_STRING("clear", stallGuardStatus(d, true, true, true, true, 1500).mode);
  d.hasSample = false;
  TEST_ASSERT_EQUAL_STRING("stale", stallGuardStatus(d, true, true, true, true, 0).mode);
  d = StallDiagnostics{};
  const std::uint32_t flags[] = {2, 4, 8, 16, 32, 1};
  const char* modes[] = {"overtemperature", "short_circuit", "short_circuit",
                         "short_circuit", "short_circuit", "temperature_warning"};
  for (unsigned i = 0; i < 6; ++i) {
    d.driverStatus = flags[i];
    const auto status = stallGuardStatus(d, false, false, false, false, 0);
    TEST_ASSERT_EQUAL_STRING(modes[i], status.mode);
    TEST_ASSERT_FALSE(status.loadValid);
  }
  d = StallDiagnostics{};
  d.globalStatus = 4;
  TEST_ASSERT_EQUAL_STRING("undervoltage", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.globalStatus = 2;
  TEST_ASSERT_EQUAL_STRING("driver_error", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.globalStatus = 1;  // Reset flag alone is not a motor fault.
  TEST_ASSERT_EQUAL_STRING("clear", stallGuardStatus(d, true, true, true, true, 0).mode);
}

void test_stall_requires_motion_mode_and_valid_speed_window() {
  StallDiagnostics d;
  TEST_ASSERT_EQUAL_STRING("disabled", stallGuardStatus(d, false, false, false, false, 0).mode);
  TEST_ASSERT_EQUAL_STRING("idle", stallGuardStatus(d, true, false, false, false, 0).mode);
  TEST_ASSERT_EQUAL_STRING("settling", stallGuardStatus(d, true, true, false, true, 0).mode);
  TEST_ASSERT_EQUAL_STRING("settling", stallGuardStatus(d, true, true, true, false, 0).mode);
  d.gconf = 4;
  TEST_ASSERT_EQUAL_STRING("spreadcycle", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.gconf = 0;
  d.driverStatus = 0x80000000U;
  TEST_ASSERT_EQUAL_STRING("no_steps", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.driverStatus = 0;
  TEST_ASSERT_EQUAL_STRING("stealthchop_inactive", stallGuardStatus(d, true, true, true, true, 0).mode);
  d = StallDiagnostics{};
  d.coolThreshold = 0;
  TEST_ASSERT_EQUAL_STRING("not_configured", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.coolThreshold = 200;
  d.tstep = 201;
  TEST_ASSERT_EQUAL_STRING("low_speed", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.tstep = 200;  // TCOOLTHRS is inclusive.
  TEST_ASSERT_EQUAL_STRING("clear", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.tstep = 50;  // TPWMTHRS is exclusive.
  TEST_ASSERT_EQUAL_STRING("high_speed", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.tstep = 51;
  TEST_ASSERT_EQUAL_STRING("clear", stallGuardStatus(d, true, true, true, true, 0).mode);
  d.stallThreshold = 0;
  d.stallResult = 0;
  TEST_ASSERT_EQUAL_STRING("threshold_unset", stallGuardStatus(d, true, true, true, true, 0).mode);
}

}  // namespace
