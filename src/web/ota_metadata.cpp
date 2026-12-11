#include "ota_controller.h"

#ifndef BLINDS_FIRMWARE_VERSION
#define BLINDS_FIRMWARE_VERSION "0.1.0"
#endif
#ifndef BLINDS_BUILD_ID
#define BLINDS_BUILD_ID "local"
#endif

static_assert(sizeof(BLINDS_FIRMWARE_VERSION) <= 24, "Firmware version too long");
static_assert(sizeof(BLINDS_BUILD_ID) <= 16, "Build ID too long");

// The ESP32 linker keeps this immediately after esp_app_desc_t in the image.
const BlindsOta::Metadata BLINDS_BUILD_METADATA
    __attribute__((section(".rodata_custom_desc"), used)) = {
        {'B', 'L', 'N', 'D', 'O', 'T', 'A', '1'}, BlindsOta::kSchema,
        "blinds-web", "esp32c3", "c3-devkitc-02-v1", BLINDS_FIRMWARE_VERSION,
        BlindsOta::kEpoch, 1,
        {PIN_STEP, PIN_DIR, PIN_ENABLE, PIN_SERVO, PIN_UART_RX, PIN_UART_TX, PIN_LED, 0},
        BLINDS_BUILD_ID, {}};
