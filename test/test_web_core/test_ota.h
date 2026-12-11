#pragma once

#include "ota_image.h"
#include "ota_access.h"
#include <array>
#include <vector>

namespace {
BlindsOta::Metadata otaTestMetadata() {
  return {{'B','L','N','D','O','T','A','1'}, 1, "blinds-web", "esp32c3",
          "c3-devkitc-02-v1", "0.1.0", 1, 1, {1,0,3,10,5,4,8,0}, "test", {}};
}

std::vector<uint8_t> otaTestImage() {
  std::vector<uint8_t> bytes(6000, 0x5a);
  bytes[0] = 0xe9;
  bytes[12] = 5;
  bytes[13] = 0;
  bytes[23] = 1;
  const uint8_t magic[] = {0x32,0x54,0xcd,0xab};
  std::memcpy(bytes.data() + 32, magic, sizeof(magic));
  const auto metadata = otaTestMetadata();
  std::memcpy(bytes.data() + BlindsOta::kMetadataOffset, &metadata, sizeof(metadata));
  return bytes;
}

void test_ota_rejects_wrong_images_and_malformed_metadata() {
  const auto current = otaTestMetadata();
  const auto original = otaTestImage();
  TEST_ASSERT_NULL(BlindsOta::validatePrefix(original.data(), original.size(), current));
  for (size_t len = 0; len < BlindsOta::kPrefixSize; ++len)
    TEST_ASSERT_NOT_NULL(BlindsOta::validatePrefix(original.data(), len, current));
  // Image magic, chip ID, digest flag, app descriptor, metadata magic/schema,
  // product, target, hardware, compatibility epoch/minimum, and pinout.
  const size_t corruptOffsets[] = {0,12,13,23,32,288,296,300,316,328,380,384};
  for (auto offset : corruptOffsets) {
    auto bytes = original;
    bytes[offset] ^= 0xff;
    TEST_ASSERT_NOT_NULL(BlindsOta::validatePrefix(bytes.data(), bytes.size(), current));
  }
  for (const auto range : {std::array<size_t,2>{300,16}, {316,12}, {328,24}, {352,24}, {392,16}}) {
    auto bytes = original;
    std::memset(bytes.data() + range[0], 'x', range[1]);
    TEST_ASSERT_NOT_NULL(BlindsOta::validatePrefix(bytes.data(), bytes.size(), current));
    bytes = original;
    bytes[range[0]] = 0;
    TEST_ASSERT_NOT_NULL(BlindsOta::validatePrefix(bytes.data(), bytes.size(), current));
  }
  auto next = current;
  next.epoch = 0;
  auto bytes = original;
  std::memcpy(bytes.data() + 288, &next, sizeof(next));
  TEST_ASSERT_NOT_NULL(BlindsOta::validatePrefix(bytes.data(), bytes.size(), current));
  next.epoch = 2;
  next.minimumSourceEpoch = 1;  // An explicitly supported forward migration.
  std::memcpy(bytes.data() + 288, &next, sizeof(next));
  TEST_ASSERT_NULL(BlindsOta::validatePrefix(bytes.data(), bytes.size(), current));
  next.minimumSourceEpoch = 2;
  std::memcpy(bytes.data() + 288, &next, sizeof(next));
  TEST_ASSERT_NOT_NULL(BlindsOta::validatePrefix(bytes.data(), bytes.size(), current));
  next = current;
  std::strcpy(next.version, "0.0.9");  // Same-epoch version changes are allowed.
  std::memcpy(bytes.data() + 288, &next, sizeof(next));
  TEST_ASSERT_NULL(BlindsOta::validatePrefix(bytes.data(), bytes.size(), current));
}

void test_ota_stream_fragmentation_preserves_every_byte() {
  const auto bytes = otaTestImage();
  const auto current = otaTestMetadata();
  for (size_t block : {1, 7, 287, 288, 415, 416, 417, 512, 1460, 4096, 6000}) {
    BlindsOta::ImageReceiver receiver;
    receiver.reset(bytes.size());
    std::vector<uint8_t> written;
    int begins = 0;
    for (size_t offset = 0; offset < bytes.size(); offset += block) {
      const size_t length = std::min(block, bytes.size() - offset);
      const auto part = receiver.accept(bytes.data() + offset, length, offset,
                                        bytes.size(), current);
      TEST_ASSERT_NULL(part.error);
      if (part.prefixReady) {
        ++begins;
        written.insert(written.end(), receiver.prefix(), receiver.prefix() + BlindsOta::kPrefixSize);
      }
      if (part.size) written.insert(written.end(), part.data, part.data + part.size);
      TEST_ASSERT_EQUAL(offset + length == bytes.size(), receiver.complete());
    }
    TEST_ASSERT_EQUAL_INT(1, begins);
    TEST_ASSERT_EQUAL_UINT(bytes.size(), written.size());
    TEST_ASSERT_EQUAL_MEMORY(bytes.data(), written.data(), bytes.size());
  }
}

void test_ota_stream_rejects_truncation_reordering_and_stays_failed() {
  auto bytes = otaTestImage();
  const auto current = otaTestMetadata();
  BlindsOta::ImageReceiver receiver;
  receiver.reset(bytes.size());
  TEST_ASSERT_NULL(receiver.accept(bytes.data(), 500, 0, bytes.size(), current).error);
  TEST_ASSERT_FALSE(receiver.complete());  // A disconnect cannot be finalized.
  TEST_ASSERT_NOT_NULL(receiver.accept(bytes.data(), 500, 0, bytes.size(), current).error);
  TEST_ASSERT_NOT_NULL(receiver.accept(bytes.data() + 500, 500, 500, bytes.size(), current).error);
  receiver.reset(bytes.size());
  TEST_ASSERT_NOT_NULL(receiver.accept(bytes.data(), bytes.size(), 0, bytes.size()-1, current).error);
  receiver.reset(bytes.size()-1);
  TEST_ASSERT_NOT_NULL(receiver.accept(bytes.data(), bytes.size(), 0, bytes.size()-1, current).error);
  receiver.reset(bytes.size());
  bytes[300] = 'x';
  const auto part = receiver.accept(bytes.data(), bytes.size(), 0, bytes.size(), current);
  TEST_ASSERT_NOT_NULL(part.error);
  TEST_ASSERT_FALSE(part.prefixReady);
  TEST_ASSERT_EQUAL_UINT(0, part.size);  // Nothing is offered to flash.
}

void test_ota_access_rejects_cross_site_rebinding_and_nonlocal_peers() {
  auto allowed = [](const char* host, const char* origin, const char* site,
                    const char* marker, uint32_t remote = 0xc0a80122,
                    uint32_t mask = 0xffffff00) {
    return BlindsOta::accessAllowed(host, "192.168.1.10", origin, site, marker,
                                    remote, 0xc0a8010a, mask);
  };
  TEST_ASSERT_TRUE(allowed("192.168.1.10", "http://192.168.1.10", "same-origin", "1"));
  TEST_ASSERT_TRUE(allowed("192.168.1.10:80", "http://192.168.1.10:80", nullptr, "1"));
  TEST_ASSERT_TRUE(allowed("blinds-test.local", "http://blinds-test.local", "same-origin", "1"));
  TEST_ASSERT_TRUE(allowed("blinds-test.local:80", nullptr, nullptr, "1")); // CLI client.
  TEST_ASSERT_FALSE(allowed("attacker.test", "http://attacker.test", "same-origin", "1"));
  TEST_ASSERT_FALSE(allowed("blinds-test.local.attacker.test", nullptr, nullptr, "1"));
  TEST_ASSERT_FALSE(allowed("blinds-test.local", "http://attacker.test", nullptr, "1"));
  TEST_ASSERT_FALSE(allowed("blinds-test.local", "null", nullptr, "1"));
  TEST_ASSERT_FALSE(allowed("blinds-test.local", nullptr, "cross-site", "1"));
  TEST_ASSERT_FALSE(allowed("blinds-test.local", nullptr, nullptr, nullptr));
  TEST_ASSERT_FALSE(allowed("blinds-test.local", nullptr, nullptr, "0"));
  TEST_ASSERT_FALSE(allowed("blinds-test.local", nullptr, nullptr, "1", 0xc0a80222));
  TEST_ASSERT_FALSE(allowed("blinds-test.local", nullptr, nullptr, "1", 0xc0a80122, 0));
}
}  // namespace
