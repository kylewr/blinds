#pragma once

#include <cstdint>

// SG_RESULT measures load only in StealthChop. It does not identify the
// mechanical cause of a stall. See TMC2209 datasheet rev. 1.09, sections 5.3/11.
struct StallGuardStatus {
  const char* mode;
  const char* level;
  const char* label;
  const char* detail;
  bool loadValid = false;
};

template <typename Diagnostics>
StallGuardStatus stallGuardStatus(const Diagnostics& d, bool enabled,
                                 bool moving, bool steady, bool sampleDuringRun,
                                 std::uint32_t ageMs) {
  if (d.faultLatched)
    return {"uart_fault", "fault", "UART fault latched",
            "Communication failed repeatedly. Retry UART before monitoring."};
  if (!d.connected)
    return {"uart_offline", "unknown", "UART unavailable",
            "No valid driver reading. Check UART wiring and retry."};
  if (!d.hasSample || ageMs > 1500)
    return {"stale", "unknown", "Waiting for fresh data",
            "The UART sample is missing or stale; stall state is unknown."};

  const auto s = d.driverStatus;
  if (s & 2U)
    return {"overtemperature", "fault", "Thermal shutdown",
            "The driver reports overtemperature shutdown."};
  if (s & 0x3CU)
    return {"short_circuit", "fault", "Motor short circuit",
            "The driver reports a coil short to ground or supply."};
  if (d.globalStatus & 4U)
    return {"undervoltage", "fault", "Charge-pump undervoltage",
            "GSTAT reports a supply fault; the flag may remain until cleared."};
  if (d.globalStatus & 2U)
    return {"driver_error", "fault", "Driver error recorded",
            "GSTAT reports a driver error. Inspect diagnostics and clear GSTAT."};
  if (s & 1U)
    return {"temperature_warning", "warning", "Temperature warning",
            "The driver is hot; load readings may be unreliable."};
  if (!enabled)
    return {"disabled", "idle", "Driver disabled",
            "Enable the stepper and move to measure motor load."};
  if (!moving)
    return {"idle", "idle", "Motor idle",
            "StallGuard cannot detect a stall at standstill."};
  if (d.gconf & 4U)
    return {"spreadcycle", "unknown", "SpreadCycle active",
            "StallGuard4 needs StealthChop. Turn off SpreadCycle in configuration."};
  if (!steady || !sampleDuringRun)
    return {"settling", "info", "Motion settling",
            "Waiting for a UART sample at steady speed; ramps can distort load."};
  if ((s & 0x80000000U) || d.tstep == 0 || d.tstep == 0xFFFFFU)
    return {"no_steps", "warning", "No step activity reported",
            "Motion is commanded, but the driver reports no usable step timing."};
  if (!(s & 0x40000000U))
    return {"stealthchop_inactive", "unknown", "StealthChop inactive",
            "The driver switched chopper mode; StallGuard4 load is unavailable."};
  if (d.coolThreshold == 0)
    return {"not_configured", "unknown", "Stall monitoring not configured",
            "Set TCOOLTHRS for the minimum monitoring speed and tune SGTHRS."};
  if (d.tstep > d.coolThreshold)
    return {"low_speed", "info", "Below monitoring speed",
            "TSTEP exceeds TCOOLTHRS; stall indication is outside its speed window."};
  if (d.tstep <= d.stealthThreshold)
    return {"high_speed", "info", "Above monitoring speed",
            "TSTEP is at or below TPWMTHRS; stall indication is outside its window."};
  if (d.stallThreshold == 0)
    return {"threshold_unset", "unknown", "Stall threshold needs tuning",
            "SGTHRS is zero. Tune sensitivity for this motor, current, and speed."};

  const std::uint16_t threshold = 2U * d.stallThreshold;
  if (d.stallResult <= threshold)
    return {"stall", "fault", "Stall / overload indication",
            "SG_RESULT reached the stall threshold. A jam or end stop is possible.", true};
  // A display-only warning band, not a second hardware stall threshold.
  const std::uint16_t warningBand = threshold / 5U > 10U ? threshold / 5U : 10U;
  if (d.stallResult <= threshold + warningBand)
    return {"near_stall", "warning", "Near stall threshold",
            "Load is within the display warning band (20% of threshold, minimum 10).", true};
  return {"clear", "ok", "Load below stall threshold",
          "Torque headroom is available at the sampled speed and current.", true};
}
