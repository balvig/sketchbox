// Tests for the recorder's buffers, the WAV header and the threshold steps.
// They run on the computer, with no device: `pio test -e native`.
#include <unity.h>

#include <math.h>

#include <vector>

#include "byte_ring.h"
#include "card_watch.h"
#include "file_rows.h"
#include "held_blocks.h"
#include "lamp_fade.h"
#include "play_convert.h"
#include "level_strip.h"
#include "loud_steps.h"
#include "volume_steps.h"
#include "speaker_pace.h"
#include "notices.h"
#include "take_name.h"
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
  held.begin(storage.data(), 5, kBlock * sizeof(int16_t));
  int16_t block[kBlock];
  for (int n = 0; n < 3; ++n) {
    fill(block, n);
    held.add(block);
  }
  TEST_ASSERT_EQUAL_UINT32(3, held.count());
  for (int i = 0; i < 3; ++i) TEST_ASSERT_TRUE(isBlock((const int16_t*)held.block(3, i), i));
  // Only the last two.
  TEST_ASSERT_TRUE(isBlock((const int16_t*)held.block(2, 0), 1));
  TEST_ASSERT_TRUE(isBlock((const int16_t*)held.block(2, 1), 2));
}

void test_held_blocks_keep_only_the_latest_when_full() {
  std::vector<int16_t> storage(5 * kBlock);
  HeldBlocks held;
  held.begin(storage.data(), 5, kBlock * sizeof(int16_t));
  int16_t block[kBlock];
  // However many have gone by, the last five are there, in order.
  for (int n = 0; n < 23; ++n) {
    fill(block, n);
    held.add(block);
    size_t count = held.count();
    TEST_ASSERT_EQUAL_UINT32(n < 5 ? n + 1 : 5, count);
    for (size_t i = 0; i < count; ++i) {
      TEST_ASSERT_TRUE(isBlock((const int16_t*)held.block(count, i), n - (int)count + 1 + (int)i));
    }
  }
}

void test_held_blocks_forget_starts_from_nothing() {
  std::vector<int16_t> storage(5 * kBlock);
  HeldBlocks held;
  held.begin(storage.data(), 5, kBlock * sizeof(int16_t));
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
  TEST_ASSERT_TRUE(isBlock((const int16_t*)held.block(2, 0), 100));
  TEST_ASSERT_TRUE(isBlock((const int16_t*)held.block(2, 1), 101));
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
  held.begin(heldStorage.data(), room, kBlock * sizeof(int16_t));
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

void test_wav_header_describes_stereo() {
  uint8_t h[wav::kHeaderSize];
  wav::buildHeader(h, 176400, 44100, 2);  // one second
  TEST_ASSERT_EQUAL_UINT16(2, get16(h + 22));       // channels
  TEST_ASSERT_EQUAL_UINT32(44100, get32(h + 24));
  TEST_ASSERT_EQUAL_UINT32(176400, get32(h + 28));  // bytes per second
  TEST_ASSERT_EQUAL_UINT16(4, get16(h + 32));       // bytes per frame
  TEST_ASSERT_EQUAL_UINT16(16, get16(h + 34));      // bits per sample
  TEST_ASSERT_EQUAL_UINT32(176400, get32(h + 40));
}

void test_wav_repair_claims_whole_stereo_frames() {
  TEST_ASSERT_EQUAL_UINT32(1000, wav::audioBytes(1044, 4));
  TEST_ASSERT_EQUAL_UINT32(1000, wav::audioBytes(1047, 4));  // part of a frame dropped
  TEST_ASSERT_EQUAL_UINT32(0, wav::audioBytes(44, 4));
}

void test_wav_header_says_how_long_a_second_is() {
  uint8_t mono[wav::kHeaderSize], stereo[wav::kHeaderSize], empty[wav::kHeaderSize] = {};
  wav::buildHeader(mono, 1000, 44100);
  wav::buildHeader(stereo, 1000, 44100, 2);
  TEST_ASSERT_EQUAL_UINT32(88200, wav::bytesPerSecond(mono));
  TEST_ASSERT_EQUAL_UINT32(176400, wav::bytesPerSecond(stereo));
  TEST_ASSERT_EQUAL_UINT32(0, wav::bytesPerSecond(empty));  // left without its header
}

void test_wav_header_describes_24_bit_stereo_at_48000() {
  uint8_t h[wav::kHeaderSize];
  wav::buildHeader(h, 288000, 48000, 2, 24);  // one second
  TEST_ASSERT_EQUAL_UINT8(2, h[22]);    // channels
  TEST_ASSERT_EQUAL_UINT32(48000, (uint32_t)h[24] | h[25] << 8 | h[26] << 16);
  TEST_ASSERT_EQUAL_UINT32(288000, wav::bytesPerSecond(h));
  TEST_ASSERT_EQUAL_UINT8(6, h[32]);    // bytes per frame
  TEST_ASSERT_EQUAL_UINT8(24, h[34]);   // bits per sample
  // A file left without its header: whole frames of 6 bytes.
  TEST_ASSERT_EQUAL_UINT32(996, wav::audioBytes(1044, 6));
  TEST_ASSERT_EQUAL_UINT32(0, wav::audioBytes(44, 6));
}

// ---- Playing a take back ----

void test_wav_format_is_read_back_from_a_header() {
  uint8_t h[wav::kHeaderSize], empty[wav::kHeaderSize] = {};
  wav::buildHeader(h, 288000, 48000, 2, 24);
  wav::Format f = wav::readFormat(h);
  TEST_ASSERT_EQUAL_UINT32(48000, f.sampleRate);
  TEST_ASSERT_EQUAL_INT(2, f.channels);
  TEST_ASSERT_EQUAL_INT(24, f.bits);
  TEST_ASSERT_EQUAL_UINT32(288000, f.dataBytes);
  wav::buildHeader(h, 1000, 44100);
  f = wav::readFormat(h);
  TEST_ASSERT_EQUAL_UINT32(44100, f.sampleRate);
  TEST_ASSERT_EQUAL_INT(1, f.channels);
  TEST_ASSERT_EQUAL_INT(16, f.bits);
  // Not a header, or not audio we know how to play.
  TEST_ASSERT_EQUAL_INT(0, wav::readFormat(empty).channels);
  wav::buildHeader(h, 1000, 44100);
  h[34] = 8;  // 8 bits
  TEST_ASSERT_EQUAL_INT(0, wav::readFormat(h).channels);
}

void test_playing_16_bit_mono_gives_both_sides_at_24_bits() {
  const int16_t file[] = {100, -200, 300, 0};
  PlayConverter c;
  c.begin(48000, 1, 16, 48000);
  int32_t out[2 * 8];
  size_t used = 0;
  size_t made = c.convert((const uint8_t*)file, 4, used, out, 8);
  TEST_ASSERT_EQUAL_UINT32(4, used);
  TEST_ASSERT_EQUAL_UINT32(3, made);  // (the last frame is only the end of a line)
  const int32_t expected[] = {25600, 25600, -51200, -51200, 76800, 76800};
  TEST_ASSERT_EQUAL_INT32_ARRAY(expected, out, 6);
}

void test_playing_24_bit_stereo_keeps_sides_and_signs() {
  // Left 0x123456 and -2; right -0x123456 and 1; then one more frame.
  const uint8_t file[] = {0x56, 0x34, 0x12, 0xAA, 0xCB, 0xED, 0xFE, 0xFF, 0xFF, 0x01, 0x00, 0x00,
                          0, 0, 0, 0, 0, 0};
  PlayConverter c;
  c.begin(48000, 2, 24, 48000);
  TEST_ASSERT_EQUAL_UINT32(6, c.frameBytes());
  int32_t out[2 * 8];
  size_t used = 0;
  TEST_ASSERT_EQUAL_UINT32(2, c.convert(file, 3, used, out, 8));
  const int32_t expected[] = {0x123456, -0x123456, -2, 1};
  TEST_ASSERT_EQUAL_INT32_ARRAY(expected, out, 4);
}

void test_playing_another_rate_draws_lines_between_samples() {
  // A file at half the rate: every sample is played, and one half way to the next.
  const int16_t file[] = {0, 100, 200, 300};
  PlayConverter c;
  c.begin(24000, 1, 16, 48000);
  int32_t out[2 * 16];
  size_t used = 0;
  size_t made = c.convert((const uint8_t*)file, 4, used, out, 16);
  TEST_ASSERT_EQUAL_UINT32(6, made);
  for (size_t i = 0; i < made; ++i) TEST_ASSERT_EQUAL_INT32((int32_t)i * 50 * 256, out[2 * i]);
}

void test_playing_44100_at_48000_makes_the_right_amount() {
  static int16_t file[4410];  // a tenth of a second, rising steadily
  for (int i = 0; i < 4410; ++i) file[i] = (int16_t)i;
  PlayConverter c;
  c.begin(44100, 1, 16, 48000);
  static int32_t out[2 * 6000];
  size_t used = 0;
  size_t made = c.convert((const uint8_t*)file, 4410, used, out, 6000);
  TEST_ASSERT_EQUAL_UINT32(4410, used);
  TEST_ASSERT_INT_WITHIN(2, 4800, (int)made);
  TEST_ASSERT_TRUE(made <= c.most(4410));
  // Still rising steadily, 44100/48000 of a step at a time.
  for (size_t i = 1; i < made; ++i) TEST_ASSERT_INT_WITHIN(2, 235, out[2 * i] - out[2 * i - 2]);
}

void test_playing_in_pieces_gives_the_same_as_all_at_once() {
  static int16_t file[1000];
  for (int i = 0; i < 1000; ++i) file[i] = (int16_t)((i * 7919) % 2000 - 1000);
  static int32_t whole[2 * 1200], pieces[2 * 1200];
  PlayConverter a, b;
  a.begin(44100, 1, 16, 48000);
  b.begin(44100, 1, 16, 48000);
  size_t used = 0;
  size_t all = a.convert((const uint8_t*)file, 1000, used, whole, 1200);
  // In pieces of 37 frames, into room for only 16 at a time.
  size_t made = 0;
  for (size_t at = 0; at < 1000;) {
    size_t piece = 1000 - at < 37 ? 1000 - at : 37, taken = 0;
    while (taken < piece) {
      size_t now = 0;
      made += b.convert((const uint8_t*)(file + at + taken), piece - taken, now, pieces + 2 * made, 16);
      taken += now;
    }
    at += piece;
  }
  // (Room that ran out may leave a last frame or two unplayed until the next call.)
  TEST_ASSERT_INT_WITHIN(16, (int)all, (int)made);
  TEST_ASSERT_EQUAL_INT32_ARRAY(whole, pieces, 2 * made);
}

// ---- The lamp that changes colour gently ----

void test_lamp_starts_dark_and_stays_put_when_there() {
  LampFade lamp;
  TEST_ASSERT_EQUAL_HEX32(0x000000, lamp.colour());
  TEST_ASSERT_TRUE(lamp.arrived());
  TEST_ASSERT_FALSE(lamp.step());
}

void test_lamp_reaches_its_colour_in_steps() {
  LampFade lamp;
  lamp.aim(0x00FF00);
  TEST_ASSERT_TRUE(lamp.step(100));
  TEST_ASSERT_EQUAL_HEX32(0x006400, lamp.colour());
  TEST_ASSERT_TRUE(lamp.step(100));
  TEST_ASSERT_EQUAL_HEX32(0x00C800, lamp.colour());
  TEST_ASSERT_TRUE(lamp.step(100));  // the last step is the shorter one that is left
  TEST_ASSERT_EQUAL_HEX32(0x00FF00, lamp.colour());
  TEST_ASSERT_TRUE(lamp.arrived());
  TEST_ASSERT_FALSE(lamp.step(100));
}

void test_lamp_goes_from_green_to_red_one_falling_as_the_other_rises() {
  LampFade lamp;
  lamp.aim(0x00FF00);
  while (lamp.step()) {}
  lamp.aim(0xFF0000);
  int steps = 0;
  while (lamp.step()) {
    ++steps;
    // Red and green always add up to full: the lights' current stays level.
    uint32_t c = lamp.colour();
    TEST_ASSERT_EQUAL_INT(255, (int)((c >> 16) & 0xFF) + (int)((c >> 8) & 0xFF));
  }
  TEST_ASSERT_EQUAL_INT(8, steps);
  TEST_ASSERT_EQUAL_HEX32(0xFF0000, lamp.colour());
}

void test_lamp_turns_round_when_aimed_elsewhere_half_way() {
  LampFade lamp;
  lamp.aim(0xFF0000);
  lamp.step(100);
  lamp.aim(0x000000);
  TEST_ASSERT_TRUE(lamp.step(100));
  TEST_ASSERT_EQUAL_HEX32(0x000000, lamp.colour());
}

// ---- Which notice shows when things happen close together ----

enum { kSaved = 1, kSending, kSent, kSkipped, kProblem };

void expectNotice(Notices& notices, uint32_t now, int kind, const char* words) {
  const Notice& notice = notices.current(now);
  TEST_ASSERT_EQUAL_INT(kind, notice.kind);
  TEST_ASSERT_EQUAL_STRING(words, notice.words);
}

void test_notice_nothing_to_show_at_first() {
  Notices notices;
  expectNotice(notices, 0, 0, "");
}

void test_notice_goes_by_itself_after_five_seconds() {
  Notices notices;
  notices.say(kSaved, "take011 12.4 s", 1000);
  expectNotice(notices, 1000, kSaved, "take011 12.4 s");
  expectNotice(notices, 5999, kSaved, "take011 12.4 s");
  expectNotice(notices, 6000, 0, "");
  expectNotice(notices, 600000, 0, "");
}

void test_notice_that_went_can_be_said_again() {
  Notices notices;
  notices.say(kProblem, "No SD card", 1000);
  expectNotice(notices, 1000, kProblem, "No SD card");
  expectNotice(notices, 6000, 0, "");
  notices.say(kProblem, "No SD card", 9000);
  expectNotice(notices, 9000, kProblem, "No SD card");
}

void test_notices_at_the_same_moment_take_turns() {
  // A take is saved and the next sound is too short, one right after the other.
  Notices notices;
  notices.say(kSaved, "take011 12.4 s", 1000);
  notices.say(kSkipped, "Too short", 1000);
  expectNotice(notices, 1000, kSaved, "take011 12.4 s");
  expectNotice(notices, 2999, kSaved, "take011 12.4 s");
  expectNotice(notices, 3000, kSkipped, "Too short");
  expectNotice(notices, 7999, kSkipped, "Too short");  // its five seconds count from when it showed
  expectNotice(notices, 8000, 0, "");
}

void test_notice_saved_is_read_before_sending_takes_over() {
  // Online, the upload starts in the same moment the take is saved.
  Notices notices;
  notices.say(kSaved, "take011 12.4 s", 1000);
  notices.background(kSending, "take011");
  expectNotice(notices, 1000, kSaved, "take011 12.4 s");
  expectNotice(notices, 2900, kSaved, "take011 12.4 s");
  expectNotice(notices, 3000, kSending, "take011");
  expectNotice(notices, 9000, kSending, "take011");
}

void test_notice_during_sending_interrupts_and_sending_comes_back() {
  Notices notices;
  notices.background(kSending, "take011");
  expectNotice(notices, 1000, kSending, "take011");
  notices.say(kSkipped, "Too short", 5000);
  expectNotice(notices, 5000, kSkipped, "Too short");
  expectNotice(notices, 6999, kSkipped, "Too short");
  expectNotice(notices, 7000, kSending, "take011");
}

void test_notice_sent_follows_when_sending_ends() {
  Notices notices;
  notices.background(kSending, "take011");
  expectNotice(notices, 1000, kSending, "take011");
  notices.background(0, "");
  notices.say(kSent, "take011 sent", 9000);
  expectNotice(notices, 9000, kSent, "take011 sent");
  expectNotice(notices, 13999, kSent, "take011 sent");
  expectNotice(notices, 14000, 0, "");
}

void test_notice_what_was_interrupted_does_not_come_back_after_sending() {
  // Saved, then sending for a while, and the upload goes on: "saved" is over.
  Notices notices;
  notices.say(kSaved, "take011 12.4 s", 1000);
  notices.background(kSending, "take011");
  expectNotice(notices, 1000, kSaved, "take011 12.4 s");
  expectNotice(notices, 4000, kSending, "take011");
  notices.background(0, "");
  expectNotice(notices, 5000, 0, "");
}

void test_notice_said_twice_in_a_row_is_shown_once() {
  Notices notices;
  notices.say(kProblem, "No SD card", 1000);
  notices.say(kProblem, "No SD card", 1100);
  notices.say(kSaved, "take011 12.4 s", 1200);
  expectNotice(notices, 1200, kProblem, "No SD card");
  expectNotice(notices, 3200, kSaved, "take011 12.4 s");
  expectNotice(notices, 5200, kSaved, "take011 12.4 s");
}

void test_notice_clear_forgets_what_happened_but_not_the_sending() {
  Notices notices;
  notices.say(kSaved, "take011 12.4 s", 1000);
  notices.say(kSkipped, "Too short", 1000);
  notices.clear();
  expectNotice(notices, 1000, 0, "");
  notices.background(kSending, "take011");
  notices.say(kProblem, "Card error", 2000);
  notices.clear();
  expectNotice(notices, 2000, kSending, "take011");
}

void test_notice_with_too_many_waiting_the_oldest_gives_way() {
  Notices notices;
  notices.say(kSaved, "one", 0);
  expectNotice(notices, 0, kSaved, "one");
  notices.say(kSaved, "two", 0);
  notices.say(kSaved, "three", 0);
  notices.say(kSaved, "four", 0);
  notices.say(kSaved, "five", 0);
  notices.say(kSaved, "six", 0);  // room for four waiting: "two" gives way
  expectNotice(notices, 2000, kSaved, "three");
  expectNotice(notices, 4000, kSaved, "four");
  expectNotice(notices, 6000, kSaved, "five");
  expectNotice(notices, 8000, kSaved, "six");
  expectNotice(notices, 13000, 0, "");
}

void test_notice_works_when_the_clock_wraps() {
  // millis() starts again from 0 after 49 days.
  Notices notices;
  notices.say(kSaved, "one", 0xFFFFFF00u);
  notices.say(kSkipped, "two", 0xFFFFFF00u);
  expectNotice(notices, 0xFFFFFF00u, kSaved, "one");
  expectNotice(notices, 0xFFFFFF00u + 1000, kSaved, "one");
  expectNotice(notices, 0xFFFFFF00u + 2000, kSkipped, "two");  // past the wrap
}

// ---- The rows of the FILES list ----

using file_rows::Groups;

void test_rows_two_groups_each_under_its_heading() {
  Groups g = {2, 3, 0};
  TEST_ASSERT_EQUAL_INT(7, file_rows::count(g));
  TEST_ASSERT_EQUAL_INT(file_rows::kWaitingHeading, file_rows::at(g, 0).kind);
  TEST_ASSERT_EQUAL_INT(file_rows::kSketch, file_rows::at(g, 1).kind);
  TEST_ASSERT_FALSE(file_rows::at(g, 1).uploaded);
  TEST_ASSERT_EQUAL_INT(0, file_rows::at(g, 1).index);
  TEST_ASSERT_EQUAL_INT(1, file_rows::at(g, 2).index);
  TEST_ASSERT_EQUAL_INT(file_rows::kUploadedHeading, file_rows::at(g, 3).kind);
  TEST_ASSERT_EQUAL_INT(file_rows::kSketch, file_rows::at(g, 4).kind);
  TEST_ASSERT_TRUE(file_rows::at(g, 4).uploaded);
  TEST_ASSERT_EQUAL_INT(0, file_rows::at(g, 4).index);
  TEST_ASSERT_EQUAL_INT(2, file_rows::at(g, 6).index);
  TEST_ASSERT_EQUAL_INT(file_rows::kNothing, file_rows::at(g, 7).kind);
  TEST_ASSERT_EQUAL_INT(file_rows::kNothing, file_rows::at(g, -1).kind);
}

void test_rows_an_empty_group_has_no_heading() {
  Groups onlyUploaded = {0, 3, 0};
  TEST_ASSERT_EQUAL_INT(4, file_rows::count(onlyUploaded));
  TEST_ASSERT_EQUAL_INT(file_rows::kUploadedHeading, file_rows::at(onlyUploaded, 0).kind);
  Groups onlyWaiting = {2, 0, 0};
  TEST_ASSERT_EQUAL_INT(3, file_rows::count(onlyWaiting));
  TEST_ASSERT_EQUAL_INT(file_rows::kWaitingHeading, file_rows::at(onlyWaiting, 0).kind);
  Groups none = {0, 0, 0};
  TEST_ASSERT_EQUAL_INT(0, file_rows::count(none));
  TEST_ASSERT_EQUAL_INT(file_rows::kNothing, file_rows::at(none, 0).kind);
}

void test_rows_a_last_row_counts_those_not_listed() {
  Groups g = {2, 198, 140};
  TEST_ASSERT_EQUAL_INT(3 + 199 + 1, file_rows::count(g));
  TEST_ASSERT_EQUAL_INT(file_rows::kSketch, file_rows::at(g, 201).kind);
  TEST_ASSERT_EQUAL_INT(197, file_rows::at(g, 201).index);
  TEST_ASSERT_EQUAL_INT(file_rows::kOlder, file_rows::at(g, 202).kind);
}

void test_rows_the_mark_starts_on_the_first_recording() {
  TEST_ASSERT_EQUAL_INT(1, file_rows::firstMark({2, 3, 0}));  // under the top heading
  TEST_ASSERT_EQUAL_INT(1, file_rows::firstMark({0, 3, 0}));
  TEST_ASSERT_EQUAL_INT(-1, file_rows::firstMark({0, 0, 0}));
}

// Rows of {2, 3, 1}: 0 heading, 1 2 waiting, 3 heading, 4 5 6 uploaded, 7 older.
void test_rows_a_marked_heading_lights_its_group_and_nothing_else() {
  Groups g = {2, 3, 1};
  bool waiting[] = {false, true, true, false, false, false, false, false};
  bool uploaded[] = {false, false, false, false, true, true, true, false};
  for (int row = 0; row < 8; ++row) {
    TEST_ASSERT_EQUAL_INT(waiting[row], file_rows::lit(g, 0, row));
    TEST_ASSERT_EQUAL_INT(uploaded[row], file_rows::lit(g, 3, row));
    TEST_ASSERT_FALSE(file_rows::lit(g, 1, row));   // the mark on a recording lights no other
    TEST_ASSERT_FALSE(file_rows::lit(g, -1, row));  // nor out of the list
  }
}

void test_rows_the_mark_stops_on_headings_and_recordings_alike() {
  Groups g = {2, 3, 0};  // heading, 2 recordings, heading, 3 recordings
  int row = 0;
  for (int expected = 1; expected <= 6; ++expected) {
    row = file_rows::step(g, row, +1);
    TEST_ASSERT_EQUAL_INT(expected, row);
  }
  // Round at the ends, both ways.
  TEST_ASSERT_EQUAL_INT(0, file_rows::step(g, 6, +1));
  TEST_ASSERT_EQUAL_INT(6, file_rows::step(g, 0, -1));
  TEST_ASSERT_EQUAL_INT(2, file_rows::step(g, 3, -1));
}

void test_rows_the_mark_skips_the_row_for_those_not_listed() {
  Groups g = {0, 3, 50};  // heading, three recordings, "+ 50 older"
  TEST_ASSERT_EQUAL_INT(0, file_rows::step(g, 3, +1));
  TEST_ASSERT_EQUAL_INT(3, file_rows::step(g, 0, -1));
}

void test_rows_the_mark_stays_when_the_list_is_empty() {
  Groups g = {0, 0, 0};
  TEST_ASSERT_EQUAL_INT(-1, file_rows::step(g, -1, +1));
}

void test_rows_the_mark_finds_a_place_after_the_list_changed() {
  // It was on the UPLOADED heading (row 3 of {2, 3}); then they were deleted.
  Groups deleted = {2, 0, 0};
  TEST_ASSERT_EQUAL_INT(2, file_rows::settle(deleted, 3));
  // Still a place for the mark: it stays.
  TEST_ASSERT_EQUAL_INT(4, file_rows::settle({2, 3, 0}, 4));
  TEST_ASSERT_EQUAL_INT(0, file_rows::settle({2, 3, 0}, 0));
  // Now the row for those not listed: up to the recording above it.
  TEST_ASSERT_EQUAL_INT(3, file_rows::settle({0, 3, 50}, 4));
  TEST_ASSERT_EQUAL_INT(-1, file_rows::settle({0, 0, 0}, 3));
}

void test_rows_scroll_to_keep_the_mark_and_its_neighbours_in_sight() {
  Groups g = {2, 9, 0};  // 13 rows, 8 on the screen
  // On the first recording, the heading above it shows.
  TEST_ASSERT_EQUAL_INT(0, file_rows::scroll(g, 0, 1, 8));
  // Moving down: nothing scrolls until the mark is one from the bottom.
  TEST_ASSERT_EQUAL_INT(0, file_rows::scroll(g, 0, 6, 8));
  TEST_ASSERT_EQUAL_INT(1, file_rows::scroll(g, 0, 7, 8));
  // At the end of the list, the last row is at the bottom.
  TEST_ASSERT_EQUAL_INT(5, file_rows::scroll(g, 4, 12, 8));
  // Round to the top again.
  TEST_ASSERT_EQUAL_INT(0, file_rows::scroll(g, 5, 1, 8));
  // Moving up: scrolls when the mark is one from the top.
  TEST_ASSERT_EQUAL_INT(5, file_rows::scroll(g, 5, 6, 8));
  TEST_ASSERT_EQUAL_INT(4, file_rows::scroll(g, 5, 5, 8));
}

void test_rows_a_short_list_never_scrolls() {
  Groups g = {2, 1, 0};  // 5 rows
  for (int marked = 0; marked < 5; ++marked) TEST_ASSERT_EQUAL_INT(0, file_rows::scroll(g, 3, marked, 8));
}

// ---- File names ----

void test_name_of_a_new_recording() {
  char name[16];
  take_name::make(name, sizeof(name), 12);
  TEST_ASSERT_EQUAL_STRING("sketch012.wav", name);
  take_name::make(name, sizeof(name), 1234);
  TEST_ASSERT_EQUAL_STRING("sketch1234.wav", name);
}

void test_name_gives_back_its_number() {
  TEST_ASSERT_EQUAL_INT(12, take_name::number("sketch012.wav"));
  TEST_ASSERT_EQUAL_INT(1234, take_name::number("sketch1234.wav"));
}

void test_name_of_anything_else_is_not_a_recording() {
  TEST_ASSERT_EQUAL_INT(0, take_name::number("notes.txt"));
  TEST_ASSERT_EQUAL_INT(0, take_name::number("sketch.wav"));
  TEST_ASSERT_EQUAL_INT(0, take_name::number("sketch012.mp3"));
  TEST_ASSERT_EQUAL_INT(0, take_name::number("sketch012.wav.part"));
  TEST_ASSERT_EQUAL_INT(0, take_name::number("sketchbook.wav"));
  TEST_ASSERT_EQUAL_INT(0, take_name::number("mysketch012.wav"));
  TEST_ASSERT_EQUAL_INT(0, take_name::number("take007.wav"));  // the name before 18 Nov 2026
  TEST_ASSERT_EQUAL_INT(0, take_name::number(""));
}

void test_name_for_showing_has_no_ending() {
  char shown[12];
  take_name::stem(shown, sizeof(shown), "sketch012.wav");
  TEST_ASSERT_EQUAL_STRING("sketch012", shown);
  take_name::stem(shown, sizeof(shown), "averyveryverylongname.wav");
  TEST_ASSERT_EQUAL_STRING("averyveryve", shown);  // cut to what fits
}

// ---- Noticing the card going out and in ----

void test_card_an_empty_slot_is_left_alone() {
  CardWatch watch;
  for (int i = 0; i < 5; ++i) TEST_ASSERT_EQUAL_INT(CardWatch::kNothing, watch.look(false, false));
}

void test_card_put_in_is_mounted() {
  CardWatch watch;
  watch.look(false, false);
  TEST_ASSERT_EQUAL_INT(CardWatch::kMount, watch.look(false, true));
  // It mounted: from now on it only has to stay.
  TEST_ASSERT_EQUAL_INT(CardWatch::kNothing, watch.look(true, true));
  TEST_ASSERT_EQUAL_INT(CardWatch::kNothing, watch.look(true, true));
}

void test_card_already_in_at_the_first_look_is_mounted_too() {
  CardWatch watch;
  TEST_ASSERT_EQUAL_INT(CardWatch::kMount, watch.look(false, true));
}

void test_card_that_does_not_mount_at_once_gets_another_try() {
  CardWatch watch;
  // Just pushed in, its contacts still settling: the first try fails.
  TEST_ASSERT_EQUAL_INT(CardWatch::kMount, watch.look(false, true));
  TEST_ASSERT_EQUAL_INT(CardWatch::kMount, watch.look(false, true));
  // The second got it.
  TEST_ASSERT_EQUAL_INT(CardWatch::kNothing, watch.look(true, true));
}

void test_card_is_given_up_on_only_at_its_last_try() {
  CardWatch watch;
  TEST_ASSERT_FALSE(watch.givenUp());
  for (int i = 0; i < CardWatch::kTries; ++i) {
    TEST_ASSERT_FALSE(watch.givenUp());
    watch.look(false, true);
  }
  TEST_ASSERT_TRUE(watch.givenUp());
  // Taken out: the next card starts afresh.
  watch.look(false, false);
  TEST_ASSERT_FALSE(watch.givenUp());
}

void test_card_that_will_not_mount_is_left_alone_after_a_few_tries() {
  CardWatch watch;
  for (int i = 0; i < CardWatch::kTries; ++i) TEST_ASSERT_EQUAL_INT(CardWatch::kMount, watch.look(false, true));
  // Still there, still not mounted: not again at every look, for ever.
  for (int i = 0; i < 5; ++i) TEST_ASSERT_EQUAL_INT(CardWatch::kNothing, watch.look(false, true));
  // Taken out and put back: tried afresh.
  TEST_ASSERT_EQUAL_INT(CardWatch::kNothing, watch.look(false, false));
  for (int i = 0; i < CardWatch::kTries; ++i) TEST_ASSERT_EQUAL_INT(CardWatch::kMount, watch.look(false, true));
  TEST_ASSERT_EQUAL_INT(CardWatch::kNothing, watch.look(false, true));
}

void test_card_taken_out_is_let_go_of() {
  CardWatch watch;
  watch.look(false, true);
  TEST_ASSERT_EQUAL_INT(CardWatch::kLetGo, watch.look(true, false));
  TEST_ASSERT_EQUAL_INT(CardWatch::kNothing, watch.look(false, false));
  TEST_ASSERT_EQUAL_INT(CardWatch::kMount, watch.look(false, true));
}

void test_card_changed_between_two_looks_is_mounted_again() {
  CardWatch watch;
  watch.look(false, true);
  watch.look(true, true);
  // Out and another one in before the next look: the mounted one no longer
  // answers, and at the look after that the new one does.
  TEST_ASSERT_EQUAL_INT(CardWatch::kLetGo, watch.look(true, false));
  TEST_ASSERT_EQUAL_INT(CardWatch::kMount, watch.look(false, true));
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

// Once a take is running, silence has a level of its own (config.h).
void test_silence_has_its_own_level_but_never_above_the_one_that_starts_a_take() {
  int quiet = loud_steps::level(3);
  TEST_ASSERT_EQUAL_INT(quiet, loud_steps::quiet(loud_steps::level(12), quiet));  // start raised: silence stays
  TEST_ASSERT_EQUAL_INT(quiet, loud_steps::quiet(loud_steps::level(4), quiet));
  TEST_ASSERT_EQUAL_INT(quiet, loud_steps::quiet(loud_steps::level(3), quiet));
  TEST_ASSERT_EQUAL_INT(loud_steps::level(2), loud_steps::quiet(loud_steps::level(2), quiet));  // start below it
}

void test_threshold_level_is_that_percent_of_full_scale() {
  TEST_ASSERT_EQUAL_INT(1310, loud_steps::level(4));
  TEST_ASSERT_EQUAL_INT(655, loud_steps::level(2));
  TEST_ASSERT_EQUAL_INT(3932, loud_steps::level(12));
}

void test_volume_goes_from_the_loudest_down_in_steps_of_3_dB() {
  TEST_ASSERT_EQUAL_INT(0, volume_steps::db(volume_steps::kTop));
  TEST_ASSERT_EQUAL_INT(-3, volume_steps::db(volume_steps::kTop - 1));
  TEST_ASSERT_EQUAL_INT(-30, volume_steps::db(0));
  TEST_ASSERT_EQUAL_INT(33, volume_steps::setting(volume_steps::kTop));  // the codec's loudest
  TEST_ASSERT_EQUAL_INT(13, volume_steps::setting(0));
}

void test_volume_stops_at_the_ends_and_mends_a_wrong_value() {
  TEST_ASSERT_EQUAL_INT(volume_steps::kTop, volume_steps::step(volume_steps::kTop, +1));
  TEST_ASSERT_EQUAL_INT(0, volume_steps::step(0, -1));
  TEST_ASSERT_EQUAL_INT(4, volume_steps::step(5, -1));
  TEST_ASSERT_EQUAL_INT(volume_steps::kTop, volume_steps::valid(99));
  TEST_ASSERT_EQUAL_INT(0, volume_steps::valid(-1));
}

// The module's library is given a percentage and makes it one of the codec's
// settings: each step must come out as the setting meant, 3 dB apart.
void test_volume_survives_the_librarys_rounding() {
  for (int step = 0; step <= volume_steps::kTop; ++step) {
    int percent = volume_steps::percent(step);
    TEST_ASSERT_TRUE(percent >= 0 && percent <= 100);
    TEST_ASSERT_EQUAL_INT(volume_steps::setting(step), (percent * 33 + 50) / 100);
  }
  TEST_ASSERT_EQUAL_INT(100, volume_steps::percent(volume_steps::kTop));
}

void test_speaker_volume_follows_the_same_steps() {
  TEST_ASSERT_EQUAL_INT(255, volume_steps::speaker(volume_steps::kTop));
  // The speaker's library squares its volume: each step down must then
  // leave 3 dB less, give or take the rounding to a whole number.
  for (int step = 1; step <= volume_steps::kTop; ++step) {
    float ratio = (float)volume_steps::speaker(step - 1) / volume_steps::speaker(step);
    float dB = 20.0f * log10f(ratio * ratio);
    TEST_ASSERT_FLOAT_WITHIN(0.3f, -3.0f, dB);
  }
  TEST_ASSERT_EQUAL_INT(45, volume_steps::speaker(-5));
}

void test_speaker_pace_nudges_the_rate_towards_what_is_wanted() {
  TEST_ASSERT_EQUAL_UINT32(48000, speaker_pace::rate(48000, 512, 512));
  TEST_ASSERT_TRUE(speaker_pace::rate(48000, 768, 512) > 48000);   // too much waiting: faster
  TEST_ASSERT_TRUE(speaker_pace::rate(48000, 256, 512) < 48000);   // too little: slower
  TEST_ASSERT_EQUAL_UINT32(48096, speaker_pace::rate(48000, 768, 512));
  // Never more than 0.4 % off, however far out the waiting is.
  TEST_ASSERT_EQUAL_UINT32(48192, speaker_pace::rate(48000, 4096, 512));
  TEST_ASSERT_EQUAL_UINT32(47808, speaker_pace::rate(48000, 0, 512));
  TEST_ASSERT_EQUAL_UINT32(48000, speaker_pace::rate(48000, 100, 0));
}

void test_speaker_gets_the_mean_of_the_two_ears() {
  TEST_ASSERT_EQUAL_INT16(1000, speaker_pace::mono(1000, 1000));
  TEST_ASSERT_EQUAL_INT16(0, speaker_pace::mono(32767, -32767));
  TEST_ASSERT_EQUAL_INT16(32767, speaker_pace::mono(32767, 32767));
  TEST_ASSERT_EQUAL_INT16(-32768, speaker_pace::mono(-32768, -32768));
}

// ---- The strip of bars on a recording's page ----

void test_strip_is_empty_until_something_is_played() {
  LevelStrip strip;
  for (int i = 0; i < LevelStrip::kBars; ++i) TEST_ASSERT_EQUAL_INT(LevelStrip::kNothing, strip.bars[i]);
}

void test_strip_puts_the_newest_at_the_right_and_moves_the_rest_left() {
  LevelStrip strip;
  strip.push(32767);
  strip.push(0);
  strip.push(3277);  // a tenth of full scale, -20 dB: not quite half way up
  const int last = LevelStrip::kBars - 1;
  TEST_ASSERT_EQUAL_INT(13, strip.bars[last]);
  TEST_ASSERT_EQUAL_INT(0, strip.bars[last - 1]);
  TEST_ASSERT_EQUAL_INT(LevelStrip::kTallest, strip.bars[last - 2]);
  TEST_ASSERT_EQUAL_INT(LevelStrip::kNothing, strip.bars[last - 3]);
  // Once it is full the oldest falls off the left end.
  for (int i = 0; i < LevelStrip::kBars; ++i) strip.push(0);
  TEST_ASSERT_EQUAL_INT(0, strip.bars[0]);
  strip.clear();
  TEST_ASSERT_EQUAL_INT(LevelStrip::kNothing, strip.bars[last]);
}

void test_strip_bars_grow_with_the_level_and_stay_in_their_room() {
  TEST_ASSERT_EQUAL_INT(0, LevelStrip::rows(0));
  TEST_ASSERT_EQUAL_INT(0, LevelStrip::rows(-5));
  TEST_ASSERT_EQUAL_INT(0, LevelStrip::rows(20));  // below the floor
  TEST_ASSERT_EQUAL_INT(LevelStrip::kTallest, LevelStrip::rows(32767));
  TEST_ASSERT_EQUAL_INT(LevelStrip::kTallest, LevelStrip::rows(40000));
  int before = 0;
  for (int level = 1; level <= 32767; level += 97) {
    int rows = LevelStrip::rows(level);
    TEST_ASSERT_TRUE(rows >= before);
    before = rows;
  }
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
  RUN_TEST(test_notice_nothing_to_show_at_first);
  RUN_TEST(test_notice_goes_by_itself_after_five_seconds);
  RUN_TEST(test_notice_that_went_can_be_said_again);
  RUN_TEST(test_notices_at_the_same_moment_take_turns);
  RUN_TEST(test_notice_saved_is_read_before_sending_takes_over);
  RUN_TEST(test_notice_during_sending_interrupts_and_sending_comes_back);
  RUN_TEST(test_notice_sent_follows_when_sending_ends);
  RUN_TEST(test_notice_what_was_interrupted_does_not_come_back_after_sending);
  RUN_TEST(test_notice_said_twice_in_a_row_is_shown_once);
  RUN_TEST(test_notice_clear_forgets_what_happened_but_not_the_sending);
  RUN_TEST(test_notice_with_too_many_waiting_the_oldest_gives_way);
  RUN_TEST(test_notice_works_when_the_clock_wraps);
  RUN_TEST(test_rows_two_groups_each_under_its_heading);
  RUN_TEST(test_rows_an_empty_group_has_no_heading);
  RUN_TEST(test_rows_a_last_row_counts_those_not_listed);
  RUN_TEST(test_rows_the_mark_starts_on_the_first_recording);
  RUN_TEST(test_rows_a_marked_heading_lights_its_group_and_nothing_else);
  RUN_TEST(test_rows_the_mark_stops_on_headings_and_recordings_alike);
  RUN_TEST(test_rows_the_mark_skips_the_row_for_those_not_listed);
  RUN_TEST(test_rows_the_mark_stays_when_the_list_is_empty);
  RUN_TEST(test_rows_the_mark_finds_a_place_after_the_list_changed);
  RUN_TEST(test_rows_scroll_to_keep_the_mark_and_its_neighbours_in_sight);
  RUN_TEST(test_rows_a_short_list_never_scrolls);
  RUN_TEST(test_name_of_a_new_recording);
  RUN_TEST(test_name_gives_back_its_number);
  RUN_TEST(test_name_of_anything_else_is_not_a_recording);
  RUN_TEST(test_name_for_showing_has_no_ending);
  RUN_TEST(test_card_an_empty_slot_is_left_alone);
  RUN_TEST(test_card_put_in_is_mounted);
  RUN_TEST(test_card_already_in_at_the_first_look_is_mounted_too);
  RUN_TEST(test_card_that_does_not_mount_at_once_gets_another_try);
  RUN_TEST(test_card_is_given_up_on_only_at_its_last_try);
  RUN_TEST(test_card_that_will_not_mount_is_left_alone_after_a_few_tries);
  RUN_TEST(test_card_taken_out_is_let_go_of);
  RUN_TEST(test_card_changed_between_two_looks_is_mounted_again);
  RUN_TEST(test_wav_header_describes_stereo);
  RUN_TEST(test_wav_repair_claims_whole_stereo_frames);
  RUN_TEST(test_wav_header_says_how_long_a_second_is);
  RUN_TEST(test_wav_header_describes_24_bit_stereo_at_48000);
  RUN_TEST(test_wav_format_is_read_back_from_a_header);
  RUN_TEST(test_playing_16_bit_mono_gives_both_sides_at_24_bits);
  RUN_TEST(test_playing_24_bit_stereo_keeps_sides_and_signs);
  RUN_TEST(test_playing_another_rate_draws_lines_between_samples);
  RUN_TEST(test_playing_44100_at_48000_makes_the_right_amount);
  RUN_TEST(test_playing_in_pieces_gives_the_same_as_all_at_once);
  RUN_TEST(test_lamp_starts_dark_and_stays_put_when_there);
  RUN_TEST(test_lamp_reaches_its_colour_in_steps);
  RUN_TEST(test_lamp_goes_from_green_to_red_one_falling_as_the_other_rises);
  RUN_TEST(test_lamp_turns_round_when_aimed_elsewhere_half_way);
  RUN_TEST(test_threshold_steps_up_and_down_through_the_choices);
  RUN_TEST(test_threshold_stops_at_the_ends);
  RUN_TEST(test_threshold_remembered_value_becomes_one_of_the_choices);
  RUN_TEST(test_threshold_level_is_that_percent_of_full_scale);
  RUN_TEST(test_silence_has_its_own_level_but_never_above_the_one_that_starts_a_take);
  RUN_TEST(test_volume_goes_from_the_loudest_down_in_steps_of_3_dB);
  RUN_TEST(test_volume_stops_at_the_ends_and_mends_a_wrong_value);
  RUN_TEST(test_volume_survives_the_librarys_rounding);
  RUN_TEST(test_speaker_volume_follows_the_same_steps);
  RUN_TEST(test_speaker_pace_nudges_the_rate_towards_what_is_wanted);
  RUN_TEST(test_speaker_gets_the_mean_of_the_two_ears);
  RUN_TEST(test_strip_is_empty_until_something_is_played);
  RUN_TEST(test_strip_puts_the_newest_at_the_right_and_moves_the_rest_left);
  RUN_TEST(test_strip_bars_grow_with_the_level_and_stay_in_their_room);
  return UNITY_END();
}
