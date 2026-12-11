#pragma once

#include "ota_image.h"

#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <esp_ota_ops.h>
#include <atomic>

extern const BlindsOta::Metadata BLINDS_BUILD_METADATA;

class OtaController {
 public:
  using Hook = void (*)();
  void begin(AsyncWebServer& server, Hook stopOutputs, Hook releaseOutputs);
  void poll(bool startupHealthy);  // Main loop only; runs output hooks here.
  bool locked() const { return locked_.load() || bootPending_.load(); }

 private:
  enum class Phase { Idle, Preparing, Ready, Uploading, Failed, Success };
  bool authorize(AsyncWebServerRequest* request, bool reply);
  bool sessionMatches(AsyncWebServerRequest* request) const;
  void start(AsyncWebServerRequest* request);
  void receive(AsyncWebServerRequest* request, uint8_t* data, size_t len,
               size_t index, size_t total);
  void finish(AsyncWebServerRequest* request);
  void cancel(AsyncWebServerRequest* request);
  void status(AsyncWebServerRequest* request);
  void fail(const char* message);
  void disconnected(AsyncWebServerRequest* request);
  static const char* phaseName(Phase phase);
  static void reply(AsyncWebServerRequest* request, int code, const String& body,
                    const char* contentType = "application/json");

  SemaphoreHandle_t mutex_ = nullptr;
  Hook stopOutputs_ = nullptr;
  Hook releaseOutputs_ = nullptr;
  std::atomic<bool> locked_{false};
  std::atomic<bool> bootPending_{false};
  uint32_t bootAt_ = 0;
  Phase phase_ = Phase::Idle;
  char token_[33]{};
  char error_[128]{};
  BlindsOta::ImageReceiver image_;
  bool handleOpen_ = false;
  bool outputsStopped_ = false;
  esp_ota_handle_t handle_ = 0;
  const esp_partition_t* partition_ = nullptr;
  AsyncWebServerRequest* owner_ = nullptr;
  uint32_t lastActivity_ = 0;
  uint32_t restartAt_ = 0;
};
