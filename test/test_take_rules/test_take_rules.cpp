// Tests for the rules that decide which sounds become takes. They run on the
// computer, with no device: `pio test -e native`.
#include <unity.h>

#include "take_rules.h"

using take_rules::Listener;
using take_rules::Settings;

namespace {

// The firmware's own figures: 44.1 kHz in blocks of 256 frames, 3 s of quiet
// ends a sound, 0.5 s of loud audio makes a take, one block of lead.
constexpr uint32_t kBlock = 256;
constexpr uint32_t kSilence = 44100 * 3;
constexpr uint32_t kShortest = 44100 / 2;
constexpr uint32_t kTail = 44100 / 2;
constexpr uint32_t kLead = 4;
constexpr uint32_t kBlocksToConfirm = (kShortest + kBlock - 1) / kBlock;  // 87
constexpr uint32_t kBlocksOfSilence = (kSilence + kBlock - 1) / kBlock;   // 517

// Without PSRAM (the Basic): the take starts on the first loud block.
Listener atOnce() {
  Listener listener;
  listener.begin(Settings{kBlock, kSilence, 0, kLead});
  return listener;
}

// With PSRAM (the Fire): only once the sound has lasted.
Listener confirming() {
  Listener listener;
  listener.begin(Settings{kBlock, kSilence, kShortest, kLead});
  return listener;
}

// Feeds the same kind of block a number of times; true if any started a take.
bool hearMany(Listener& listener, bool loud, uint32_t blocks) {
  bool started = false;
  for (uint32_t i = 0; i < blocks; ++i) started |= listener.hear(loud);
  return started;
}

}  // namespace

void setUp() {}
void tearDown() {}

// ---- Starting a take ----

void test_quiet_never_starts_a_take() {
  Listener basic = atOnce();
  Listener fire = confirming();
  TEST_ASSERT_FALSE(hearMany(basic, false, 2000));
  TEST_ASSERT_FALSE(hearMany(fire, false, 2000));
}

void test_at_once_the_first_loud_block_starts_the_take() {
  Listener listener = atOnce();
  hearMany(listener, false, 50);
  TEST_ASSERT_TRUE(listener.hear(true));
  TEST_ASSERT_EQUAL_UINT32(1 + kLead, listener.blocksToKeep());
  TEST_ASSERT_EQUAL_UINT32(kBlock, listener.loudFrames());
}

void test_confirming_starts_once_half_a_second_was_loud() {
  Listener listener = confirming();
  TEST_ASSERT_FALSE(hearMany(listener, true, kBlocksToConfirm - 1));
  TEST_ASSERT_TRUE(listener.hear(true));
  // The whole sound so far goes into the take, with the lead before it.
  TEST_ASSERT_EQUAL_UINT32(kBlocksToConfirm + kLead, listener.blocksToKeep());
  TEST_ASSERT_EQUAL_UINT32(kBlocksToConfirm * kBlock, listener.loudFrames());
}

void test_confirming_a_click_does_not_start_a_take() {
  Listener listener = confirming();
  TEST_ASSERT_FALSE(listener.hear(true));
  TEST_ASSERT_FALSE(hearMany(listener, false, 2000));
}

void test_confirming_clicks_close_together_add_up() {
  Listener listener = confirming();
  // One loud block, then a second of quiet, over and over: the loud blocks
  // count towards the same sound, the quiet ones do not count at all.
  for (uint32_t i = 0; i < kBlocksToConfirm - 1; ++i) {
    TEST_ASSERT_FALSE(listener.hear(true));
    TEST_ASSERT_FALSE(hearMany(listener, false, 172));
  }
  TEST_ASSERT_TRUE(listener.hear(true));
  TEST_ASSERT_EQUAL_UINT32(kBlocksToConfirm * kBlock, listener.loudFrames());
  // Everything from the first click on is kept, quiet included.
  TEST_ASSERT_EQUAL_UINT32((kBlocksToConfirm - 1) * 173 + 1 + kLead, listener.blocksToKeep());
}

void test_confirming_three_seconds_of_quiet_starts_the_count_again() {
  Listener listener = confirming();
  TEST_ASSERT_FALSE(hearMany(listener, true, kBlocksToConfirm - 1));
  TEST_ASSERT_FALSE(hearMany(listener, false, kBlocksOfSilence));
  // One more loud block would have been enough; now it is the first of a new sound.
  TEST_ASSERT_FALSE(listener.hear(true));
  TEST_ASSERT_FALSE(hearMany(listener, true, kBlocksToConfirm - 2));
  TEST_ASSERT_TRUE(listener.hear(true));
  TEST_ASSERT_EQUAL_UINT32(kBlocksToConfirm + kLead, listener.blocksToKeep());
}

void test_confirming_just_under_three_seconds_of_quiet_keeps_the_count() {
  Listener listener = confirming();
  TEST_ASSERT_FALSE(hearMany(listener, true, kBlocksToConfirm - 1));
  TEST_ASSERT_FALSE(hearMany(listener, false, kBlocksOfSilence - 1));
  TEST_ASSERT_TRUE(listener.hear(true));
}

void test_confirming_only_a_loud_block_starts_the_take() {
  Listener listener = confirming();
  hearMany(listener, true, kBlocksToConfirm - 1);
  TEST_ASSERT_FALSE(listener.hear(false));
  TEST_ASSERT_TRUE(listener.hear(true));
}

void test_forget_drops_a_sound_in_progress() {
  Listener listener = confirming();
  hearMany(listener, true, kBlocksToConfirm - 1);
  listener.forget();
  TEST_ASSERT_FALSE(listener.hear(true));
}

// ---- Ending a take ----

void test_take_ends_after_three_seconds_of_quiet() {
  uint32_t lastLoud = 100000;
  TEST_ASSERT_FALSE(take_rules::ended(lastLoud + kSilence - 1, lastLoud, kSilence));
  TEST_ASSERT_TRUE(take_rules::ended(lastLoud + kSilence, lastLoud, kSilence));
}

// ---- Keeping a take ----

void test_take_with_too_little_sound_is_thrown_away() {
  // Ten seconds long, but only just under half a second of it loud.
  TEST_ASSERT_EQUAL_UINT32(0, take_rules::framesToKeep(441000, 300000, kShortest - 1, kShortest, kTail));
}

void test_take_with_enough_sound_is_cut_half_a_second_after_the_last_sound() {
  TEST_ASSERT_EQUAL_UINT32(300000 + kTail,
                           take_rules::framesToKeep(441000, 300000, kShortest, kShortest, kTail));
}

void test_take_is_not_made_longer_than_it_is() {
  // Disarmed while sound was still playing: there is no tail to keep.
  TEST_ASSERT_EQUAL_UINT32(441000, take_rules::framesToKeep(441000, 440000, 400000, kShortest, kTail));
  // Fewer frames reached the card than were counted (some were dropped).
  TEST_ASSERT_EQUAL_UINT32(200000, take_rules::framesToKeep(200000, 300000, 100000, kShortest, kTail));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_quiet_never_starts_a_take);
  RUN_TEST(test_at_once_the_first_loud_block_starts_the_take);
  RUN_TEST(test_confirming_starts_once_half_a_second_was_loud);
  RUN_TEST(test_confirming_a_click_does_not_start_a_take);
  RUN_TEST(test_confirming_clicks_close_together_add_up);
  RUN_TEST(test_confirming_three_seconds_of_quiet_starts_the_count_again);
  RUN_TEST(test_confirming_just_under_three_seconds_of_quiet_keeps_the_count);
  RUN_TEST(test_confirming_only_a_loud_block_starts_the_take);
  RUN_TEST(test_forget_drops_a_sound_in_progress);
  RUN_TEST(test_take_ends_after_three_seconds_of_quiet);
  RUN_TEST(test_take_with_too_little_sound_is_thrown_away);
  RUN_TEST(test_take_with_enough_sound_is_cut_half_a_second_after_the_last_sound);
  RUN_TEST(test_take_is_not_made_longer_than_it_is);
  return UNITY_END();
}
