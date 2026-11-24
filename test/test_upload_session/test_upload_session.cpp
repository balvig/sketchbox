// Tests for the arithmetic of sending a file to Dropbox in pieces
// (lib/dropbox_sync/upload_session.h). The header is included by its path:
// the rest of that library needs the device.
#include <unity.h>

#include "../../lib/dropbox_sync/upload_session.h"

void setUp() {}
void tearDown() {}

void test_a_file_goes_in_pieces_of_4_MB_and_a_last_one() {
  const uint32_t kPiece = upload_session::kPieceBytes;
  TEST_ASSERT_EQUAL_UINT32(4194304, kPiece);
  TEST_ASSERT_EQUAL_UINT32(1000, upload_session::piece(0, 1000));             // a small file: one piece
  TEST_ASSERT_EQUAL_UINT32(kPiece, upload_session::piece(0, kPiece));         // exactly one
  TEST_ASSERT_EQUAL_UINT32(kPiece, upload_session::piece(0, kPiece + 1));
  TEST_ASSERT_EQUAL_UINT32(1, upload_session::piece(kPiece, kPiece + 1));     // and the odd byte
  TEST_ASSERT_EQUAL_UINT32(0, upload_session::piece(kPiece + 1, kPiece + 1)); // nothing left
  TEST_ASSERT_EQUAL_UINT32(0, upload_session::piece(0, 0));
  // Every byte of a long take is sent once: 200 MB, more than one upload takes.
  uint32_t size = 200u * 1024 * 1024 + 123, offset = 0, pieces = 0;
  while (uint32_t n = upload_session::piece(offset, size)) {
    offset += n;
    ++pieces;
  }
  TEST_ASSERT_EQUAL_UINT32(size, offset);
  TEST_ASSERT_EQUAL_UINT32(51, pieces);
}

void test_the_sessions_id_is_read_from_the_reply() {
  char id[64];
  TEST_ASSERT_TRUE(upload_session::id("{\"session_id\": \"pid_upload_session:ABCdef-123_x\"}", id, sizeof(id)));
  TEST_ASSERT_EQUAL_STRING("pid_upload_session:ABCdef-123_x", id);
  TEST_ASSERT_TRUE(upload_session::id("{\"session_id\":\"AAAA\"}", id, sizeof(id)));
  TEST_ASSERT_EQUAL_STRING("AAAA", id);
  TEST_ASSERT_FALSE(upload_session::id("{\"error_summary\": \"other/..\"}", id, sizeof(id)));
  TEST_ASSERT_FALSE(upload_session::id("", id, sizeof(id)));
  TEST_ASSERT_FALSE(upload_session::id("{\"session_id\": \"\"}", id, sizeof(id)));
  TEST_ASSERT_FALSE(upload_session::id("{\"session_id\": \"cut off", id, sizeof(id)));
  // One that does not fit is refused, not cut short.
  char small[8];
  TEST_ASSERT_FALSE(upload_session::id("{\"session_id\": \"12345678\"}", small, sizeof(small)));
  TEST_ASSERT_TRUE(upload_session::id("{\"session_id\": \"1234567\"}", small, sizeof(small)));
}

void test_the_right_offset_is_read_from_a_refusal() {
  // Both ways Dropbox might write it: beside the tag, or under its name.
  TEST_ASSERT_EQUAL_INT64(8388608, upload_session::correctOffset(
      "{\"error_summary\": \"incorrect_offset/..\", \"error\": {\".tag\": \"incorrect_offset\", \"correct_offset\": 8388608}}"));
  TEST_ASSERT_EQUAL_INT64(12, upload_session::correctOffset(
      "{\"error\": {\".tag\": \"lookup_failed\", \"lookup_failed\": {\".tag\": \"incorrect_offset\", \"correct_offset\":12}}}"));
  TEST_ASSERT_EQUAL_INT64(0, upload_session::correctOffset("{\"correct_offset\": 0}"));
  // More than 4 GB is still a number.
  TEST_ASSERT_EQUAL_INT64(5000000000LL, upload_session::correctOffset("{\"correct_offset\": 5000000000}"));
  TEST_ASSERT_EQUAL_INT64(-1, upload_session::correctOffset("{\"error\": {\".tag\": \"not_found\"}}"));
  TEST_ASSERT_EQUAL_INT64(-1, upload_session::correctOffset("{\"correct_offset\": null}"));
  TEST_ASSERT_EQUAL_INT64(-1, upload_session::correctOffset(""));
}

void test_a_session_is_carried_on_after_trouble_that_is_not_its_own() {
  TEST_ASSERT_TRUE(upload_session::carriesOn(0, ""));     // no reply: the connection went
  TEST_ASSERT_TRUE(upload_session::carriesOn(500, ""));   // Dropbox's fault
  TEST_ASSERT_TRUE(upload_session::carriesOn(503, ""));
  TEST_ASSERT_TRUE(upload_session::carriesOn(401, ""));   // a new access token will do
  TEST_ASSERT_TRUE(upload_session::carriesOn(429, ""));   // told to slow down
  TEST_ASSERT_TRUE(upload_session::carriesOn(409, "{\"error\": {\".tag\": \"incorrect_offset\", \"correct_offset\": 4194304}}"));
  // The session itself is no good: the file starts again.
  TEST_ASSERT_FALSE(upload_session::carriesOn(409, "{\"error\": {\".tag\": \"not_found\"}}"));
  TEST_ASSERT_FALSE(upload_session::carriesOn(409, "{\"error\": {\".tag\": \"closed\"}}"));
  TEST_ASSERT_FALSE(upload_session::carriesOn(400, "Error in call to API function"));
  TEST_ASSERT_FALSE(upload_session::carriesOn(413, ""));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_a_file_goes_in_pieces_of_4_MB_and_a_last_one);
  RUN_TEST(test_the_sessions_id_is_read_from_the_reply);
  RUN_TEST(test_the_right_offset_is_read_from_a_refusal);
  RUN_TEST(test_a_session_is_carried_on_after_trouble_that_is_not_its_own);
  return UNITY_END();
}
