// The plain-arithmetic side of sending a file to Dropbox in pieces (an
// "upload session": start, append_v2 for each piece, finish). Dropbox's
// single upload call is for files under 150 MB; a session has no such limit,
// and what has got there stays there, so a try that fails is carried on, not
// begun again. Nothing here touches the network, so it is tested on a
// computer (test/test_upload_session).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace upload_session {

// How much goes in one append. Dropbox takes up to 150 MB in one request;
// smaller pieces mean less to send again after a failure. 4 MB is some 16 s
// at the speed an ESP32 uploads.
constexpr uint32_t kPieceBytes = 4u << 20;

// The size of the piece that starts at `offset` in a file of `size` bytes.
inline uint32_t piece(uint32_t offset, uint32_t size) {
  if (offset >= size) return 0;
  uint32_t left = size - offset;
  return left < kPieceBytes ? left : kPieceBytes;
}

// The session's id, from the reply to start: {"session_id": "..."}. False
// if there is none or it does not fit.
inline bool id(const char* reply, char* out, size_t size) {
  const char* at = strstr(reply, "\"session_id\"");
  if (!at) return false;
  at = strchr(at + 12, ':');
  if (!at) return false;
  at = strchr(at, '"');
  if (!at) return false;
  const char* end = strchr(++at, '"');
  if (!end || end == at || (size_t)(end - at) >= size) return false;
  memcpy(out, at, end - at);
  out[end - at] = 0;
  return true;
}

// Dropbox refuses a piece sent at the wrong place in the file and says where
// it has got to ("correct_offset": 12345). That happens when a piece did
// arrive but its reply was lost. -1 if the reply says no such thing.
inline int64_t correctOffset(const char* reply) {
  const char* at = strstr(reply, "\"correct_offset\"");
  if (!at) return -1;
  at = strchr(at + 16, ':');
  if (!at) return -1;
  ++at;
  while (*at == ' ') ++at;
  if (*at < '0' || *at > '9') return -1;
  return (int64_t)strtoull(at, nullptr, 10);
}

// After a call ended with `code` (0: no reply at all) and `reply`: whether
// the session can be carried on at the next try. Yes after trouble that is
// not the session's own: no reply, Dropbox's own faults (5xx), a stale
// access token (401), being told to slow down (429), and the wrong offset
// when the right one is given. No after any other refusal: the session is
// gone, closed or was never right, and the file starts again.
inline bool carriesOn(int code, const char* reply) {
  if (code == 0 || code == 200 || code >= 500) return true;
  if (code == 401 || code == 429) return true;
  return code == 409 && correctOffset(reply) >= 0;
}

}  // namespace upload_session
