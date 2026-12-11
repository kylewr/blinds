#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace BlindsOta {

constexpr std::size_t kMetadataOffset = 288;  // Image + segment + ESP app descriptor.
constexpr std::uint32_t kSchema = 1;
constexpr std::uint32_t kEpoch = 1;
constexpr char kMagic[8] = {'B', 'L', 'N', 'D', 'O', 'T', 'A', '1'};

// Fixed-width, little-endian on-disk format. Keep in sync with tools/check_ota.py.
struct Metadata {
  char magic[8];
  std::uint32_t schema;
  char product[16];
  char target[12];
  char hardware[24];
  char version[24];
  std::uint32_t epoch;
  std::uint32_t minimumSourceEpoch;
  std::uint8_t pins[8];  // STEP, DIR, ENABLE, servo, UART RX, UART TX, LED, reserved.
  char build[16];
  std::uint8_t reserved[8];
};
static_assert(sizeof(Metadata) == 128, "OTA metadata format changed");
constexpr std::size_t kPrefixSize = kMetadataOffset + sizeof(Metadata);

template<std::size_t N>
inline bool validText(const char (&text)[N]) {
  if (!text[0] || !std::memchr(text, '\0', N)) return false;
  for (std::size_t i = 0; i < N && text[i]; ++i) {
    if (text[i] < 32 || text[i] > 126) return false;
  }
  return true;
}

// Validate the bounded prefix before opening or erasing the inactive OTA slot.
inline const char* validatePrefix(const std::uint8_t* data, std::size_t size,
                                  const Metadata& current) {
  if (size < kPrefixSize) return "Firmware header is truncated";
  if (data[0] != 0xe9 || data[12] != 5 || data[13] != 0)
    return "Expected an ESP32-C3 application image";
  if (data[23] != 1) return "Firmware must include its image SHA-256 digest";
  const std::uint8_t appMagic[] = {0x32, 0x54, 0xcd, 0xab};
  if (std::memcmp(data + 32, appMagic, sizeof(appMagic)) != 0)
    return "Upload firmware.bin, not a factory or bootloader image";
  Metadata candidate;
  std::memcpy(&candidate, data + kMetadataOffset, sizeof(candidate));
  if (std::memcmp(candidate.magic, kMagic, sizeof(kMagic)) != 0 ||
      candidate.schema != kSchema)
    return "Missing or unsupported blinds OTA metadata";
  if (!validText(candidate.product) || !validText(candidate.target) ||
      !validText(candidate.hardware) || !validText(candidate.version) ||
      !validText(candidate.build)) return "Malformed firmware metadata";
  if (std::strcmp(candidate.product, current.product) != 0 ||
      std::strcmp(candidate.target, current.target) != 0 ||
      std::strcmp(candidate.hardware, current.hardware) != 0 ||
      std::memcmp(candidate.pins, current.pins, sizeof(current.pins)) != 0)
    return "Firmware product, target, hardware, or pinout does not match";
  if (candidate.minimumSourceEpoch == 0 ||
      candidate.minimumSourceEpoch > candidate.epoch ||
      candidate.minimumSourceEpoch > current.epoch || candidate.epoch < current.epoch)
    return "Firmware compatibility epoch does not allow this update";
  return nullptr;
}

}  // namespace BlindsOta
