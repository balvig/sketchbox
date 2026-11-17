#include "dropbox.h"

#include <Preferences.h>
#include <WiFiClientSecure.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha256.h>

#include <atomic>

#include "dropbox_ca.h"

namespace dropbox {

namespace {

constexpr char kHost[] = "api.dropboxapi.com";
// Fetch a new access token this long before the old one runs out.
constexpr uint32_t kEarlyMs = 10 * 60 * 1000;

Preferences store;
String appKey;
SemaphoreHandle_t lock = nullptr;  // guards the strings below
String refreshToken;
String access;
uint32_t accessUntilMs = 0;
String pendingCode;
char verifier[65] = "";  // random, made at start-up; proves the code is ours
char message[48] = "";
std::atomic<bool> isLinked{false};

struct Locked {
  Locked() { xSemaphoreTake(lock, portMAX_DELAY); }
  ~Locked() { xSemaphoreGive(lock); }
};

void say(const char* text) {
  Locked guard;
  strlcpy(message, text, sizeof(message));
  Serial.printf("dropbox: %s\n", text);
}

// Letters Dropbox accepts in a code or token without escaping; anything else
// in what the user typed is dropped.
String cleaned(const String& text) {
  String out;
  for (char c : text) {
    if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.') out += c;
  }
  return out;
}

// Pulls the string value of `key` out of a JSON reply.
String field(const String& json, const char* key) {
  int at = json.indexOf(String("\"") + key + "\"");
  if (at < 0) return "";
  at = json.indexOf(':', at);
  int from = json.indexOf('"', at);
  int to = json.indexOf('"', from + 1);
  return from < 0 || to < 0 ? String() : json.substring(from + 1, to);
}

// Posts a form to Dropbox's token address. Returns the HTTP status, 0 if
// Dropbox could not be reached, with the reply's body in `reply`.
int post(const String& form, String& reply) {
  WiFiClientSecure client;
  client.setCACert(kDropboxRoots);
  if (!client.connect(kHost, 443)) return 0;
  client.printf("POST /oauth2/token HTTP/1.1\r\n"
                "Host: %s\r\n"
                "Content-Type: application/x-www-form-urlencoded\r\n"
                "Content-Length: %u\r\n"
                "Connection: close\r\n\r\n",
                kHost, (unsigned)form.length());
  client.print(form);
  for (uint32_t waited = 0; waited < 20000 && client.connected() && !client.available(); waited += 20) {
    delay(20);
  }
  String status = client.readStringUntil('\n');
  int code = status.length() > 12 ? status.substring(9, 12).toInt() : 0;
  while (client.connected() && client.readStringUntil('\n').length() > 1) {
  }  // skip the headers
  reply = client.readString();
  return code;
}

// The code Dropbox shows the user becomes a refresh token.
void exchange(const String& code) {
  say("Linking...");
  String reply;
  int status = post("grant_type=authorization_code&code=" + code + "&code_verifier=" + verifier +
                        "&client_id=" + appKey,
                    reply);
  String fresh = field(reply, "refresh_token");
  if (status != 200 || fresh.isEmpty()) {
    Serial.printf("dropbox: linking failed, status %d: %s\n", status, reply.substring(0, 200).c_str());
    say(status == 0 ? "Dropbox could not be reached. Try again."
                    : "Dropbox did not accept the code. Get a new one.");
    return;
  }
  uint32_t lasts = field(reply, "expires_in").toInt();
  {
    Locked guard;
    refreshToken = fresh;
    access = field(reply, "access_token");
    // expires_in is a number, which field() does not read; four hours is
    // what Dropbox gives, and a refusal is handled anyway.
    accessUntilMs = millis() + (lasts ? lasts * 1000 : 4 * 3600 * 1000) - kEarlyMs;
  }
  store.putString("refresh", fresh);
  isLinked.store(true);
  say("Linked to Dropbox.");
}

}  // namespace

void begin(const char* key) {
  appKey = key ? key : "";
  lock = xSemaphoreCreateMutex();
  store.begin("dropbox");
  if (store.isKey("refresh")) refreshToken = store.getString("refresh", "");
  isLinked.store(!refreshToken.isEmpty());
  strlcpy(message, isLinked.load() ? "Linked to Dropbox." : "Not linked yet.", sizeof(message));
  // 64 random letters from the hardware generator.
  static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
  for (size_t i = 0; i < sizeof(verifier) - 1; ++i) verifier[i] = letters[esp_random() % 62];
}

bool configured() { return !appKey.isEmpty(); }

bool linked() { return isLinked.load(); }

String authorizeUrl() {
  // The challenge is the SHA-256 of the verifier, in URL-safe base64.
  uint8_t hash[32];
  mbedtls_sha256_ret((const uint8_t*)verifier, strlen(verifier), hash, 0);
  unsigned char encoded[48];
  size_t length = 0;
  mbedtls_base64_encode(encoded, sizeof(encoded), &length, hash, sizeof(hash));
  String challenge;
  for (size_t i = 0; i < length && encoded[i] != '='; ++i) {
    challenge += encoded[i] == '+' ? '-' : encoded[i] == '/' ? '_' : (char)encoded[i];
  }
  return String("https://www.dropbox.com/oauth2/authorize?client_id=") + appKey +
         "&response_type=code&token_access_type=offline&code_challenge_method=S256"
         "&code_challenge=" + challenge;
}

void submitCode(const String& code) {
  Locked guard;
  pendingCode = cleaned(code);
}

void unlink() {
  {
    Locked guard;
    refreshToken = "";
    access = "";
  }
  store.remove("refresh");
  isLinked.store(false);
  say("Not linked yet.");
}

const char* status() {
  static char copy[sizeof(message)];
  Locked guard;
  strcpy(copy, message);
  return copy;
}

void work() {
  String code;
  {
    Locked guard;
    code = pendingCode;
    pendingCode = "";
  }
  if (!code.isEmpty()) exchange(code);
}

bool accessToken(String& token) {
  String refresh;
  {
    Locked guard;
    if (!access.isEmpty() && (int32_t)(accessUntilMs - millis()) > 0) {
      token = access;
      return true;
    }
    refresh = refreshToken;
  }
  if (refresh.isEmpty()) return false;
  String reply;
  int status = post("grant_type=refresh_token&refresh_token=" + refresh +
                        "&client_id=" + appKey,
                    reply);
  String fresh = field(reply, "access_token");
  if (status != 200 || fresh.isEmpty()) {
    Serial.printf("dropbox: no access token, status %d: %s\n", status, reply.substring(0, 200).c_str());
    // 400 or 401 here means the authorisation itself was withdrawn.
    if (status == 400 || status == 401) say("Dropbox no longer accepts this device. Link again.");
    return false;
  }
  Locked guard;
  access = fresh;
  accessUntilMs = millis() + 4 * 3600 * 1000 - kEarlyMs;
  token = access;
  return true;
}

void rejected() {
  Locked guard;
  access = "";
}

}  // namespace dropbox
