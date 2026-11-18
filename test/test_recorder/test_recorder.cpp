// Tests for the recorder's buffers, the WAV header and the threshold steps.
// They run on the computer, with no device: `pio test -e native`.
#include <unity.h>

#include <vector>

#include "byte_ring.h"
#include "held_blocks.h"
#include "loud_steps.h"
#include "take_rules.h"
#include "wav_header.h"

namespace {

constexpr size_t kBlock = 256;  // frames in a block, as in the firmware

// A block in which every sample says which block it is and where in it, so
// that audio out of order, repeated or missing shows.
void fill(int16_t* block, int number) {
  for (size_t i = 0; i < kBlock; ++i) block[i] = (int16_t)(number * 7 + i);
}
bool isBlock(const int16_t* block, int number) {
  for (size_t i = 0; i < kBlock; ++i) {
    if (block[i] != (int16_t)(number * 7 + i)) return false;
  }
  return true;
}

uint32_t get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
uint16_t get16(const uint8_t* p) { return p[0] | p[1] << 8; }

}  // namespace

void setUp() {}
void tearDown() {}

// ---- The buffer between capture and card ----

void test_ring_gives_back_what_was_put_in() {
  uint8_t storage[16];
  ByteRing ring;
  ring.begin(storage, sizeof(storage));
  TEST_ASSERT_TRUE(ring.put("abcdef", 6));
  TEST_ASSERT_EQUAL_UINT32(6, ring.waiting());
  uint8_t out[16];
  TEST_ASSERT_EQUAL_UINT32(6, ring.take(out, sizeof(out)));
  TEST_ASSERT_EQUAL_MEMORY("abcdef", out, 6);
  TEST_ASSERT_EQUAL_UINT32(0, ring.waiting());
}

void test_ring_takes_no_more_than_asked() {
  uint8_t storage[16];
  ByteRing ring;
  ring.begin(storage, sizeof(storage));
  ring.put("abcdef", 6);
  uint8_t out[4];
  TEST_ASSERT_EQUAL_UINT32(4, ring.take(out, 4));
  TEST_ASSERT_EQUAL_MEMORY("abcd", out, 4);
  TEST_ASSERT_EQUAL_UINT32(2, ring.take(out, 4));
  TEST_ASSERT_EQUAL_MEMORY("ef", out, 2);
  TEST_ASSERT_EQUAL_UINT32(0, ring.take(out, 4));
}

void test_ring_refuses_what_does_not_fit_and_keeps_the_rest() {
  uint8_t storage[8];
  ByteRing ring;
  ring.begin(storage, sizeof(storage));
  TEST_ASSERT_TRUE(ring.put("abcdef", 6));
  TEST_ASSERT_FALSE(ring.put("XYZ", 3));  // one byte too many
  TEST_ASSERT_TRUE(ring.put("gh", 2));    // exactly full
  uint8_t out[8];
  TEST_ASSERT_EQUAL_UINT32(8, ring.take(out, 8));
  TEST_ASSERT_EQUAL_MEMORY("abcdefgh", out, 8);
}

void test_ring_keeps_the_order_across_its_end() {
  // Blocks of 6 bytes through a ring of 16: every write and read position
  // comes up, including the ones that straddle the end.
  uint8_t storage[16];
  ByteRing ring;
  ring.begin(storage, sizeof(storage));
  uint8_t next = 0, expected = 0;
  for (int round = 0; round < 1000; ++round) {
    uint8_t in[6];
    for (uint8_t& b : in) b = next++;
    TEST_ASSERT_TRUE(ring.put(in, sizeof(in)));
    if (round % 2) {
      uint8_t out[12];
      TEST_ASSERT_EQUAL_UINT32(12, ring.take(out, sizeof(out)));
      for (uint8_t b : out) TEST_ASSERT_EQUAL_UINT8(expected++, b);
    }
  }
}

void test_ring_still_works_when_its_counters_wrap() {
  // The counters are 32 bits and count every byte ever put in. Start them
  // just short of wrapping by pushing 4 GB through a big ring.
  static uint8_t storage[1 << 20];
  static uint8_t chunk[1 << 20];
  ByteRing ring;
  ring.begin(storage, sizeof(storage));
  for (int i = 0; i < 4095; ++i) {
    TEST_ASSERT_TRUE(ring.put(chunk, sizeof(chunk)));
    TEST_ASSERT_EQUAL_UINT32(sizeof(chunk), ring.take(chunk, sizeof(chunk)));
  }
  // 1 MB short of 4 GB. These go over.
  uint8_t next = 0, expected = 0;
  for (int round = 0; round < 400000; ++round) {
    uint8_t in[6];
    for (uint8_t& b : in) b = next++;
    TEST_ASSERT_TRUE(ring.put(in, sizeof(in)));
    uint8_t out[6];
    TEST_ASSERT_EQUAL_UINT32(6, ring.take(out, sizeof(out)));
    for (uint8_t b : out) TEST_ASSERT_EQUAL_UINT8(expected++, b);
  }
}

void test_ring_clear_empties_it() {
  uint8_t storage[8];
  ByteRing ring;
  ring.begin(storage, sizeof(storage));
  ring.put("abc", 3);
  ring.clear();
  TEST_ASSERT_EQUAL_UINT32(0, ring.waiting());
  TEST_ASSERT_TRUE(ring.put("12345678", 8));
}

// ---- The audio held back while listening ----

void test_held_blocks_come_back_oldest_first() {
  std::vector<int16_t> storage(5 * kBlock);
  HeldBlocks held;
  held.begin(storage.data(), 5, kBlock);
  int16_t block[kBlock];
  for (int n = 0; n < 3; ++n) {
    fill(block, n);
    held.add(block);
  }
  TEST_ASSERT_EQUAL_UINT32(3, held.count());
  for (int i = 0; i < 3; ++i) TEST_ASSERT_TRUE(isBlock(held.block(3, i), i));
  // Only the last two.
  TEST_ASSERT_TRUE(isBlock(held.block(2, 0), 1));
  TEST_ASSERT_TRUE(isBlock(held.block(2, 1), 2));
}

void test_held_blocks_keep_only_the_latest_when_full() {
  std::vector<int16_t> storage(5 * kBlock);
  HeldBlocks held;
  held.begin(storage.data(), 5, kBlock);
  int16_t block[kBlock];
  // However many have gone by, the last five are there, in order.
  for (int n = 0; n < 23; ++n) {
    fill(block, n);
    held.add(block);
    size_t count = held.count();
    TEST_ASSERT_EQUAL_UINT32(n < 5 ? n + 1 : 5, count);
    for (size_t i = 0; i < count; ++i) {
      TEST_ASSERT_TRUE(isBlock(held.block(count, i), n - (int)count + 1 + (int)i));
    }
  }
}

void test_held_blocks_forget_starts_from_nothing() {
  std::vector<int16_t> storage(5 * kBlock);
  HeldBlocks held;
  held.begin(storage.data(), 5, kBlock);
  int16_t block[kBlock];
  for (int n = 0; n < 7; ++n) {
    fill(block, n);
    held.add(block);
  }
  held.forget();
  TEST_ASSERT_EQUAL_UINT32(0, held.count());
  fill(block, 100);
  held.add(block);
  fill(block, 101);
  held.add(block);
  TEST_ASSERT_EQUAL_UINT32(2, held.count());
  TEST_ASSERT_TRUE(isBlock(held.block(2, 0), 100));
  TEST_ASSERT_TRUE(isBlock(held.block(2, 1), 101));
}

// ---- The start of a take, all parts together ----

// What the capture task does with a block while listening and recording,
// with the same parts in the same order. `loudFrom`: the first loud block.
// Returns the numbers of the blocks that ended up in the take's audio.
std::vector<int> record(uint32_t confirmFrames, int loudFrom, int quietFrom, int quietTo, int blocks) {
  constexpr uint32_t kSilence = 44100 * 3;
  constexpr uint32_t kLead = 4;
  size_t room = kLead + (confirmFrames ? (confirmFrames + kSilence) / kBlock + 2 : 1);
  std::vector<int16_t> heldStorage(room * kBlock);
  HeldBlocks held;
  held.begin(heldStorage.data(), room, kBlock);
  static uint8_t ringStorage[1 << 21];
  ByteRing ring;
  ring.begin(ringStorage, sizeof(ringStorage));
  take_rules::Listener listener;
  listener.begin({(uint32_t)kBlock, kSilence, confirmFrames, kLead});

  bool recording = false;
  int16_t block[kBlock];
  for (int n = 0; n < blocks; ++n) {
    fill(block, n);
    bool loud = n >= loudFrom && !(n >= quietFrom && n < quietTo);
    if (!recording) {
      held.add(block);
      if (listener.hear(loud)) {
        size_t keep = listener.blocksToKeep();
        if (keep > held.count()) keep = held.count();
        for (size_t i = 0; i < keep; ++i) {
          TEST_ASSERT_TRUE(ring.put(held.block(keep, i), kBlock * 2));
        }
        recording = true;
      }
    } else {
      TEST_ASSERT_TRUE(ring.put(block, kBlock * 2));
    }
  }

  // Read the take back and say which blocks it is made of.
  std::vector<int> numbers;
  int16_t out[kBlock];
  while (ring.take((uint8_t*)out, sizeof(out)) == sizeof(out)) {
    int number = (out[0] - 0) / 7;
    TEST_ASSERT_TRUE(isBlock(out, number));
    numbers.push_back(number);
  }
  return numbers;
}

void expectRun(const std::vector<int>& numbers, int first, int last) {
  TEST_ASSERT_EQUAL_INT(last - first + 1, (int)numbers.size());
  for (size_t i = 0; i < numbers.size(); ++i) TEST_ASSERT_EQUAL_INT(first + (int)i, numbers[i]);
}

void test_take_on_the_basic_starts_four_blocks_before_the_sound() {
  // No waiting: the store holds five blocks, so the take begins with the
  // four before the sound and carries on without a gap.
  std::vector<int> take = record(0, 100, 0, 0, 300);
  expectRun(take, 96, 299);
}

void test_take_on_the_fire_starts_at_the_sound_although_it_started_later() {
  // The sound starts at block 100 and is accepted 86 blocks later. The take
  // still begins four blocks before the sound, with nothing missing or twice.
  std::vector<int> take = record(22050, 100, 0, 0, 400);
  expectRun(take, 96, 399);
}

void test_take_on_the_fire_keeps_a_slow_start_whole() {
  // Loud for 50 blocks, quiet for 500 (just under 3 s), loud again: accepted
  // 37 blocks into the second part, and the take reaches back to the first.
  std::vector<int> take = record(22050, 100, 150, 650, 900);
  expectRun(take, 96, 899);
}

void test_take_right_after_switching_on_has_no_stale_audio() {
  // Sound from the second block on: there are not four blocks before it yet.
  std::vector<int> take = record(0, 1, 0, 0, 50);
  expectRun(take, 0, 49);
}

// ---- The WAV header ----

void test_wav_header_describes_16_bit_mono_at_44100() {
  uint8_t h[wav::kHeaderSize];
  wav::buildHeader(h, 88200, 44100);  // one second
  TEST_ASSERT_EQUAL_MEMORY("RIFF", h, 4);
  TEST_ASSERT_EQUAL_UINT32(88200 + 36, get32(h + 4));  // the file's size less 8
  TEST_ASSERT_EQUAL_MEMORY("WAVEfmt ", h + 8, 8);
  TEST_ASSERT_EQUAL_UINT32(16, get32(h + 16));
  TEST_ASSERT_EQUAL_UINT16(1, get16(h + 20));  // PCM
  TEST_ASSERT_EQUAL_UINT16(1, get16(h + 22));  // channels
  TEST_ASSERT_EQUAL_UINT32(44100, get32(h + 24));
  TEST_ASSERT_EQUAL_UINT32(88200, get32(h + 28));  // bytes per second
  TEST_ASSERT_EQUAL_UINT16(2, get16(h + 32));      // bytes per frame
  TEST_ASSERT_EQUAL_UINT16(16, get16(h + 34));     // bits per sample
  TEST_ASSERT_EQUAL_MEMORY("data", h + 36, 4);
  TEST_ASSERT_EQUAL_UINT32(88200, get32(h + 40));
}

void test_wav_header_holds_a_long_take() {
  // Six hours: about 1.9 GB, past where a signed 32-bit size would break.
  uint32_t bytes = 6u * 3600 * 88200;
  uint8_t h[wav::kHeaderSize];
  wav::buildHeader(h, bytes, 44100);
  TEST_ASSERT_EQUAL_UINT32(bytes + 36, get32(h + 4));
  TEST_ASSERT_EQUAL_UINT32(bytes, get32(h + 40));
}

void test_wav_file_without_its_header_is_told_apart() {
  uint8_t empty[wav::kHeaderSize] = {};
  TEST_ASSERT_FALSE(wav::hasHeader(empty));
  uint8_t filled[wav::kHeaderSize];
  wav::buildHeader(filled, 1000, 44100);
  TEST_ASSERT_TRUE(wav::hasHeader(filled));
}

void test_wav_repair_claims_all_the_audio_in_whole_samples() {
  TEST_ASSERT_EQUAL_UINT32(0, wav::audioBytes(0));
  TEST_ASSERT_EQUAL_UINT32(0, wav::audioBytes(44));
  TEST_ASSERT_EQUAL_UINT32(1000, wav::audioBytes(1044));
  TEST_ASSERT_EQUAL_UINT32(1000, wav::audioBytes(1045));  // half a sample dropped
}

// ---- The threshold steps ----

void test_threshold_steps_up_and_down_through_the_choices() {
  int expected[] = {2, 3, 4, 6, 8, 12};
  int percent = 2;
  for (int i = 1; i < 6; ++i) {
    percent = loud_steps::step(percent, +1);
    TEST_ASSERT_EQUAL_INT(expected[i], percent);
  }
  for (int i = 4; i >= 0; --i) {
    percent = loud_steps::step(percent, -1);
    TEST_ASSERT_EQUAL_INT(expected[i], percent);
  }
}

void test_threshold_stops_at_the_ends() {
  TEST_ASSERT_EQUAL_INT(2, loud_steps::step(2, -1));
  TEST_ASSERT_EQUAL_INT(12, loud_steps::step(12, +1));
}

void test_threshold_remembered_value_becomes_one_of_the_choices() {
  TEST_ASSERT_EQUAL_INT(4, loud_steps::valid(4));
  TEST_ASSERT_EQUAL_INT(6, loud_steps::valid(5));    // between two: the one above
  TEST_ASSERT_EQUAL_INT(2, loud_steps::valid(0));
  TEST_ASSERT_EQUAL_INT(2, loud_steps::valid(-3));
  TEST_ASSERT_EQUAL_INT(12, loud_steps::valid(100));
}

void test_threshold_level_is_that_percent_of_full_scale() {
  TEST_ASSERT_EQUAL_INT(1310, loud_steps::level(4));
  TEST_ASSERT_EQUAL_INT(655, loud_steps::level(2));
  TEST_ASSERT_EQUAL_INT(3932, loud_steps::level(12));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_ring_gives_back_what_was_put_in);
  RUN_TEST(test_ring_takes_no_more_than_asked);
  RUN_TEST(test_ring_refuses_what_does_not_fit_and_keeps_the_rest);
  RUN_TEST(test_ring_keeps_the_order_across_its_end);
  RUN_TEST(test_ring_still_works_when_its_counters_wrap);
  RUN_TEST(test_ring_clear_empties_it);
  RUN_TEST(test_held_blocks_come_back_oldest_first);
  RUN_TEST(test_held_blocks_keep_only_the_latest_when_full);
  RUN_TEST(test_held_blocks_forget_starts_from_nothing);
  RUN_TEST(test_take_on_the_basic_starts_four_blocks_before_the_sound);
  RUN_TEST(test_take_on_the_fire_starts_at_the_sound_although_it_started_later);
  RUN_TEST(test_take_on_the_fire_keeps_a_slow_start_whole);
  RUN_TEST(test_take_right_after_switching_on_has_no_stale_audio);
  RUN_TEST(test_wav_header_describes_16_bit_mono_at_44100);
  RUN_TEST(test_wav_header_holds_a_long_take);
  RUN_TEST(test_wav_file_without_its_header_is_told_apart);
  RUN_TEST(test_wav_repair_claims_all_the_audio_in_whole_samples);
  RUN_TEST(test_threshold_steps_up_and_down_through_the_choices);
  RUN_TEST(test_threshold_stops_at_the_ends);
  RUN_TEST(test_threshold_remembered_value_becomes_one_of_the_choices);
  RUN_TEST(test_threshold_level_is_that_percent_of_full_scale);
  return UNITY_END();
}
