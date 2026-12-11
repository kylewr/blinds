#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace BlindsOta {

// Restrict authority as well as Origin: comparing Origin to an arbitrary Host
// alone would accept an attacker-controlled hostname after DNS rebinding.
inline bool accessAllowed(const char* host, const char* localAddress,
                          const char* origin, const char* fetchSite,
                          const char* marker, std::uint32_t remote,
                          std::uint32_t local, std::uint32_t mask) {
  char localWithPort[24];
  std::snprintf(localWithPort, sizeof(localWithPort), "%s:80", localAddress);
  if (std::strcmp(host, localAddress) && std::strcmp(host, localWithPort) &&
      std::strcmp(host, "blinds-test.local") && std::strcmp(host, "blinds-test.local:80"))
    return false;
  if (!mask || (remote & mask) != (local & mask) || !marker || std::strcmp(marker, "1"))
    return false;
  char expectedOrigin[48];
  std::snprintf(expectedOrigin, sizeof(expectedOrigin), "http://%s", host);
  return (!origin || std::strcmp(origin, expectedOrigin) == 0) &&
         (!fetchSite || std::strcmp(fetchSite, "cross-site") != 0);
}
}  // namespace BlindsOta
