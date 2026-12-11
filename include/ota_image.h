#pragma once

#include "ota_metadata.h"
#include <algorithm>

namespace BlindsOta {

// A bounded streaming parser, independent of HTTP and flash. Failed streams
// remain failed, so a later fragment cannot accidentally resume flash writes.
class ImageReceiver {
 public:
  struct Part {
    const char* error = nullptr;
    bool prefixReady = false;
    const std::uint8_t* data = nullptr;
    std::size_t size = 0;
  };

  void reset(std::size_t expected) {
    expected_ = expected;
    received_ = prefixBytes_ = 0;
    validated_ = false;
    error_ = nullptr;
  }

  Part accept(const std::uint8_t* data, std::size_t len, std::size_t index,
              std::size_t total, const Metadata& current) {
    if (error_) return {error_};
    if (total != expected_ || index != received_ || len > expected_ - received_) {
      error_ = "Upload length or byte order is invalid";
      return {error_};
    }
    received_ += len;
    bool prefixReady = false;
    if (!validated_) {
      const std::size_t copy = std::min(len, sizeof(prefix_) - prefixBytes_);
      std::memcpy(prefix_ + prefixBytes_, data, copy);
      prefixBytes_ += copy;
      data += copy;
      len -= copy;
      if (prefixBytes_ < sizeof(prefix_)) return {};
      error_ = validatePrefix(prefix_, sizeof(prefix_), current);
      if (error_) return {error_};
      validated_ = prefixReady = true;
    }
    return {nullptr, prefixReady, data, len};
  }

  bool complete() const { return !error_ && validated_ && received_ == expected_; }
  std::size_t received() const { return received_; }
  std::size_t expected() const { return expected_; }
  const std::uint8_t* prefix() const { return prefix_; }

 private:
  std::size_t expected_ = 0;
  std::size_t received_ = 0;
  std::size_t prefixBytes_ = 0;
  bool validated_ = false;
  const char* error_ = nullptr;
  std::uint8_t prefix_[kPrefixSize]{};
};
}  // namespace BlindsOta
