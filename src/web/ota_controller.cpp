#include "ota_controller.h"
#include "ota_access.h"
#include "ota_ui.h"

#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_random.h>
#include <esp_app_desc.h>

#ifndef OTA_PASSWORD
#define OTA_PASSWORD ""
#endif

// Arduino otherwise confirms an OTA image before setup() has even run.
extern "C" bool verifyRollbackLater() { return true; }

namespace {
constexpr uint32_t kTimeoutMs = 30000;
constexpr char kOtaPassword[] = OTA_PASSWORD;

class Guard {
 public:
  explicit Guard(SemaphoreHandle_t mutex) : mutex_(mutex) {
    xSemaphoreTake(mutex_, portMAX_DELAY);
  }
  ~Guard() { xSemaphoreGive(mutex_); }
 private:
  SemaphoreHandle_t mutex_;
};

void randomToken(char (&output)[33]) {
  uint8_t bytes[16];
  esp_fill_random(bytes, sizeof(bytes));
  constexpr char hex[] = "0123456789abcdef";
  for (size_t i = 0; i < sizeof(bytes); ++i) {
    output[2 * i] = hex[bytes[i] >> 4];
    output[2 * i + 1] = hex[bytes[i] & 15];
  }
  output[32] = '\0';
}

bool parseSize(const String& text, size_t& result) {
  if (text.isEmpty() || text.length() > 8) return false;
  size_t value = 0;
  for (size_t i = 0; i < text.length(); ++i) {
    if (text[i] < '0' || text[i] > '9') return false;
    value = value * 10 + text[i] - '0';
  }
  result = value;
  return true;
}
}  // namespace

void OtaController::reply(AsyncWebServerRequest* request, int code,
                          const String& body, const char* contentType) {
  auto* response = request->beginResponse(code, contentType, body);
  response->addHeader("Cache-Control", "no-store");
  response->addHeader("X-Content-Type-Options", "nosniff");
  response->addHeader("X-Frame-Options", "DENY");
  response->addHeader("Content-Security-Policy",
                      "default-src 'self'; script-src 'unsafe-inline'; "
                      "style-src 'unsafe-inline'; frame-ancestors 'none'; "
                      "base-uri 'none'; form-action 'none'");
  request->send(response);
}

const char* OtaController::phaseName(Phase phase) {
  switch (phase) {
    case Phase::Idle: return "idle";
    case Phase::Preparing: return "preparing";
    case Phase::Ready: return "ready";
    case Phase::Uploading: return "uploading";
    case Phase::Failed: return "failed";
    case Phase::Success: return "success";
  }
  return "unknown";
}

void OtaController::begin(AsyncWebServer& server, Hook stopOutputs,
                         Hook releaseOutputs) {
  stopOutputs_ = stopOutputs;
  releaseOutputs_ = releaseOutputs;
  bootAt_ = millis();
  esp_ota_img_states_t bootState;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &bootState) == ESP_OK)
    bootPending_.store(bootState == ESP_OTA_IMG_PENDING_VERIFY);
  mutex_ = xSemaphoreCreateMutex();
  if (!mutex_) {
    Serial.println("OTA disabled: could not allocate its mutex");
    return;
  }

  if (kOtaPassword[0] == '\0') Serial.println("OTA disabled: set the OTA_PASSWORD build flag");
  else Serial.println("OTA authentication configured (user: admin)");

  server.on("/update", HTTP_GET, [](AsyncWebServerRequest* request) {
    reply(request, 200, OTA_UI, "text/html");
  });
  server.on("/api/ota/status", HTTP_GET,
            [this](AsyncWebServerRequest* request) { status(request); });
  server.on("/api/ota/start", HTTP_POST,
            [this](AsyncWebServerRequest* request) { start(request); });
  server.on("/api/ota/cancel", HTTP_POST,
            [this](AsyncWebServerRequest* request) { cancel(request); });
  server.on("/api/ota/upload", HTTP_POST,
            [this](AsyncWebServerRequest* request) { finish(request); }, nullptr,
            [this](AsyncWebServerRequest* request, uint8_t* data, size_t len,
                   size_t index, size_t total) { receive(request, data, len, index, total); });
}

bool OtaController::authorize(AsyncWebServerRequest* request, bool sendReply) {
  // A fixed authority also blocks browser DNS-rebinding attacks.
  const String host = request->host();
  const String address = WiFi.localIP().toString();
  const IPAddress remote = request->client()->remoteIP();
  const uint32_t mask = static_cast<uint32_t>(WiFi.subnetMask());
  const auto* origin = request->getHeader("Origin");
  const auto* fetchSite = request->getHeader("Sec-Fetch-Site");
  const auto* marker = request->getHeader("X-Blinds-OTA");
  if (!BlindsOta::accessAllowed(host.c_str(), address.c_str(),
        origin ? origin->value().c_str() : nullptr,
        fetchSite ? fetchSite->value().c_str() : nullptr,
        marker ? marker->value().c_str() : nullptr,
        static_cast<uint32_t>(remote), static_cast<uint32_t>(WiFi.localIP()), mask)) {
    if (sendReply) reply(request, 403, "{\"error\":\"Use the controller's LAN IP or blinds-test.local\"}");
    return false;
  }
  if (kOtaPassword[0] == '\0') {
    if (sendReply) reply(request, 503, "{\"error\":\"OTA disabled: set the OTA_PASSWORD build flag\"}");
    return false;
  }
  if (!request->authenticate("admin", kOtaPassword)) {
    if (sendReply) reply(request, 401, "{\"error\":\"Incorrect OTA password\"}");
    return false;
  }
  return true;
}

bool OtaController::sessionMatches(AsyncWebServerRequest* request) const {
  const auto* header = request->getHeader("X-OTA-Token");
  return token_[0] && header && header->value() == token_;
}

void OtaController::start(AsyncWebServerRequest* request) {
  if (!authorize(request, true)) return;
  const auto* sizeHeader = request->getHeader("X-Firmware-Size");
  size_t size = 0;
  const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
  if (request->contentLength() != 0 || !sizeHeader ||
      !parseSize(sizeHeader->value(), size) || size < BlindsOta::kPrefixSize ||
      !next || size > next->size) {
    reply(request, 400, "{\"error\":\"Invalid firmware size or no suitable OTA slot\"}");
    return;
  }
  String body;
  int code = 202;
  {
    Guard guard(mutex_);
    if (locked()) {
      code = 409;
      body = "{\"error\":\"An update or startup verification is already active\"}";
    } else {
      image_.reset(size);
      error_[0] = '\0';
      partition_ = next;
      owner_ = nullptr;
      randomToken(token_);
      lastActivity_ = millis();
      phase_ = Phase::Preparing;
      locked_.store(true);
      body = String("{\"token\":\"") + token_ + "\"}";
    }
  }
  reply(request, code, body);
}

// Called with mutex held; never changes the boot partition on failure.
void OtaController::fail(const char* message) {
  if (handleOpen_) esp_ota_abort(handle_);
  handleOpen_ = false;
  strlcpy(error_, message, sizeof(error_));
  phase_ = Phase::Failed;
  owner_ = nullptr;
  token_[0] = '\0';
}

void OtaController::receive(AsyncWebServerRequest* request, uint8_t* data,
                           size_t len, size_t index, size_t total) {
  if (!authorize(request, false)) return;
  Guard guard(mutex_);
  if (!sessionMatches(request)) return;
  if (index == 0 && phase_ == Phase::Ready) {
    if (request->contentType() != "application/octet-stream" ||
        request->hasHeader("Transfer-Encoding") || total != image_.expected()) return;
    owner_ = request;
    phase_ = Phase::Uploading;
    request->onDisconnect([this, request]() { disconnected(request); });
  }
  if (owner_ != request || phase_ != Phase::Uploading) return;
  lastActivity_ = millis();
  const auto part = image_.accept(data, len, index, total, BLINDS_BUILD_METADATA);
  if (part.error) { fail(part.error); return; }
  if (part.prefixReady) {
    esp_err_t result = esp_ota_begin(partition_, OTA_WITH_SEQUENTIAL_WRITES, &handle_);
    if (result != ESP_OK) { fail(esp_err_to_name(result)); return; }
    handleOpen_ = true;
    result = esp_ota_write(handle_, image_.prefix(), BlindsOta::kPrefixSize);
    if (result != ESP_OK) { fail(esp_err_to_name(result)); return; }
  }
  if (part.size) {
    const esp_err_t result = esp_ota_write(handle_, part.data, part.size);
    if (result != ESP_OK) fail(esp_err_to_name(result));
  }
}

void OtaController::finish(AsyncWebServerRequest* request) {
  if (!authorize(request, true)) return;
  String body;
  int code = 400;
  {
    Guard guard(mutex_);
    if (owner_ == request && phase_ == Phase::Uploading && sessionMatches(request)) {
      if (!image_.complete() || !handleOpen_) {
        fail("Firmware upload is incomplete");
      } else {
        // esp_ota_end verifies the complete ESP image, including its SHA-256.
        const esp_err_t result = esp_ota_end(handle_);
        handleOpen_ = false;  // The API frees its handle even on error.
        if (result != ESP_OK) fail(esp_err_to_name(result));
        else {
          const esp_err_t activated = esp_ota_set_boot_partition(partition_);
          if (activated != ESP_OK) fail(esp_err_to_name(activated));
          else {
            phase_ = Phase::Success;
            owner_ = nullptr;
            token_[0] = '\0';
            restartAt_ = millis();
            code = 200;
          }
        }
      }
    }
    JsonDocument document;
    if (code == 200) document["state"] = "success";
    else document["error"] = phase_ == Phase::Failed ? error_ :
        "No matching ready upload session, or wrong upload content type/size";
    serializeJson(document, body);
  }
  reply(request, code, body);
}

void OtaController::disconnected(AsyncWebServerRequest* request) {
  Guard guard(mutex_);
  if (owner_ == request && phase_ == Phase::Uploading) fail("Upload connection was lost");
}

void OtaController::cancel(AsyncWebServerRequest* request) {
  if (!authorize(request, true)) return;
  bool cancelled = false;
  {
    Guard guard(mutex_);
    if (sessionMatches(request) && locked() && phase_ != Phase::Success) {
      fail("Update cancelled; outputs remain off");
      cancelled = true;
    }
  }
  reply(request, cancelled ? 200 : 409, cancelled ? "{}" :
        "{\"error\":\"No cancellable session with that token\"}");
}

void OtaController::status(AsyncWebServerRequest* request) {
  if (!authorize(request, true)) return;
  String body;
  {
    Guard guard(mutex_);
    JsonDocument document;
    document["state"] = phaseName(phase_);
    document["locked"] = locked();
    document["bootPending"] = bootPending_.load();
    document["received"] = image_.received();
    document["size"] = image_.expected();
    document["error"] = error_;
    document["version"] = BLINDS_BUILD_METADATA.version;
    document["build"] = BLINDS_BUILD_METADATA.build;
    document["hardware"] = BLINDS_BUILD_METADATA.hardware;
    char imageId[65];
    const auto* description = esp_app_get_description();
    for (size_t i = 0; i < sizeof(description->app_elf_sha256); ++i)
      snprintf(imageId + 2 * i, 3, "%02x", description->app_elf_sha256[i]);
    document["imageId"] = imageId;
    const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
    document["maxSize"] = next ? next->size : 0;
    serializeJson(document, body);
  }
  reply(request, 200, body);
}

void OtaController::poll(bool startupHealthy) {
  if (bootPending_.load()) {
    if (millis() - bootAt_ >= 60000) {
      stopOutputs_();
      Serial.println("OTA startup check failed; reverting firmware");
      esp_ota_mark_app_invalid_rollback_and_reboot();
      ESP.restart();  // Also recover if the rollback API unexpectedly returns.
    } else if (startupHealthy && millis() - bootAt_ >= 10000) {
      stopOutputs_();
      if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
        bootPending_.store(false);
        Serial.println("OTA startup check passed");
      }
      releaseOutputs_();
    }
  }
  if (!mutex_ || xSemaphoreTake(mutex_, 0) != pdTRUE) return;
  if (phase_ == Phase::Preparing) {
    stopOutputs_();
    outputsStopped_ = true;
    phase_ = Phase::Ready;
  }
  if (locked_.load() && phase_ != Phase::Success && phase_ != Phase::Failed &&
      millis() - lastActivity_ >= kTimeoutMs) fail("Update timed out; outputs remain off");
  if (phase_ == Phase::Failed && locked_.load()) {
    if (outputsStopped_) releaseOutputs_();
    outputsStopped_ = false;
    locked_.store(false);
  }
  const bool restart = phase_ == Phase::Success && millis() - restartAt_ >= 1500;
  xSemaphoreGive(mutex_);
  if (restart) ESP.restart();
}
