// Troll Bot — Telegram: a queue of short messages and a raw HTTPS POST to the Bot API
// sendMessage method. Sending blocks for up to SEND_TIMEOUT_MS, so it only happens on the
// comms task (loop) or explicitly via sendNow() from a task that may block.
#include "telegram.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

namespace troll {

namespace {
constexpr uint32_t    RATE_LIMIT_MS   = 20000;   // one message per 20 s, whatever the pranks think
constexpr uint16_t    SEND_TIMEOUT_MS = 8000;
constexpr const char* API_HOST        = "https://api.telegram.org/bot";
constexpr const char* API_METHOD      = "/sendMessage";
constexpr size_t      LOG_BODY_MAX    = 120;
}  // namespace

void Telegram::begin(Settings& cfg) {
  cfg_ = &cfg;
  if (q_ == nullptr) {
    q_ = xQueueCreate(TELEGRAM_QUEUE_LEN, sizeof(Msg));
    if (q_ == nullptr) log_e("telegram: queue allocation failed");
  }
  log_i("telegram: %s", configured() ? "configured" : "not configured");
}

bool Telegram::configured() const {
  return cfg_ != nullptr && cfg_->telegramEnabled && cfg_->tgToken[0] != 0 && cfg_->tgChatId[0] != 0;
}

bool Telegram::busy() const {
  if (sending_) return true;
  if (q_ == nullptr || !configured() || WiFi.status() != WL_CONNECTED) return false;
  return uxQueueMessagesWaiting(q_) > 0;
}

bool Telegram::enqueue(const char* utf8) {
  if (!configured() || q_ == nullptr || utf8 == nullptr || utf8[0] == 0) return false;
  Msg m;
  strncpy(m.text, utf8, sizeof(m.text) - 1);
  m.text[sizeof(m.text) - 1] = 0;
  if (xQueueSend(q_, &m, 0) != pdTRUE) {
    log_w("telegram: queue full, message dropped");
    return false;
  }
  return true;
}

void Telegram::loop() {
  if (q_ == nullptr || uxQueueMessagesWaiting(q_) == 0) return;
  if (!configured()) {
    // Switched off after something was queued: throw the backlog away.
    xQueueReset(q_);
    return;
  }
  if (WiFi.status() != WL_CONNECTED) return;           // keep it queued until the network is back
  const uint32_t now = millis();
  if (lastSendAt_ != 0 && elapsed(now, lastSendAt_) < RATE_LIMIT_MS) return;
  Msg m;
  sending_ = true;                       // set before the queue empties: busy() never reads "idle" in between
  if (xQueueReceive(q_, &m, 0) == pdTRUE) sendNow(m.text);
  sending_ = false;
}

bool Telegram::sendNow(const char* utf8) {
  if (!configured() || utf8 == nullptr || utf8[0] == 0) return false;
  if (WiFi.status() != WL_CONNECTED) {
    failed_++;
    log_w("telegram: no network, message lost");
    return false;
  }
  lastSendAt_ = millis();

  // Local copies: the panel may rewrite Settings while we talk to the server.
  char token[sizeof(cfg_->tgToken)];
  char chat[sizeof(cfg_->tgChatId)];
  strncpy(token, cfg_->tgToken, sizeof(token) - 1); token[sizeof(token) - 1] = 0;
  strncpy(chat, cfg_->tgChatId, sizeof(chat) - 1);  chat[sizeof(chat) - 1] = 0;

  String url;
  url.reserve(strlen(API_HOST) + strlen(token) + strlen(API_METHOD) + 1);
  url += API_HOST;
  url += token;
  url += API_METHOD;

  JsonDocument doc;
  doc["chat_id"] = chat;
  doc["text"]    = utf8;
  String body;
  serializeJson(doc, body);

  WiFiClientSecure client;
  client.setInsecure();    // no CA bundle on board; the message is not a secret anyway
  // Seconds. The core's default is 120 s, which would freeze the comms task on a network that
  // accepts the TCP connection and then stalls the TLS handshake.
  client.setHandshakeTimeout(SEND_TIMEOUT_MS / 1000);
  HTTPClient https;
  https.setConnectTimeout(SEND_TIMEOUT_MS);
  https.setTimeout(SEND_TIMEOUT_MS);
  https.setReuse(false);
  if (!https.begin(client, url)) {
    failed_++;
    log_e("telegram: https begin failed");
    return false;
  }
  https.addHeader("Content-Type", "application/json");
  const int code = https.POST(body);
  bool ok = code == HTTP_CODE_OK;
  if (!ok) {
    String reply = code > 0 ? https.getString() : String();
    if (reply.length() > LOG_BODY_MAX) reply = reply.substring(0, LOG_BODY_MAX);
    log_w("telegram: send failed, HTTP %d %s", code, reply.c_str());
  }
  https.end();

  if (ok) { sent_++;   log_i("telegram: sent (%u total)", (unsigned)sent_); }
  else    { failed_++; }
  return ok;
}

}  // namespace troll
