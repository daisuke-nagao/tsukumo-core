/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "keys.h"

static KeyDecoder d;

void setUp(void) { keys_init(&d); }
void tearDown(void) {}

// Feeds every byte of s and returns the key of the last one. A sequence
// completes a key only on its last byte, so every earlier byte must be NONE.
static Key feed(const char *s) {
  size_t n = strlen(s);
  Key k = KEY_NONE;
  for (size_t i = 0; i < n; i++) {
    k = keys_feed(&d, (UB)s[i]);
    if (i + 1 < n) {
      char msg[64];
      snprintf(msg, sizeof msg, "byte %zu of a sequence", i);
      TEST_ASSERT_EQUAL_INT_MESSAGE(KEY_NONE, k, msg);
    }
  }
  return k;
}

static const struct {
  UB byte;
  Key key;
} ground_keys[] = {
    {'a', KEY_LEFT},   {'A', KEY_LEFT},  {'h', KEY_LEFT},  {'d', KEY_RIGHT},
    {'D', KEY_RIGHT},  {'l', KEY_RIGHT}, {' ', KEY_START}, {'\r', KEY_START},
    {'\n', KEY_START}, {'p', KEY_PAUSE}, {'P', KEY_PAUSE}, {'q', KEY_QUIT},
    {'Q', KEY_QUIT},
};
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static Key ground_key(unsigned byte) {
  for (size_t i = 0; i < COUNT(ground_keys); i++)
    if (ground_keys[i].byte == byte)
      return ground_keys[i].key;
  return KEY_NONE;
}

void test_the_documented_letters_and_whitespace_are_game_keys(void) {
  for (size_t i = 0; i < COUNT(ground_keys); i++) {
    keys_init(&d);
    char msg[32];
    snprintf(msg, sizeof msg, "byte 0x%02X", ground_keys[i].byte);
    TEST_ASSERT_EQUAL_INT_MESSAGE(ground_keys[i].key,
                                  keys_feed(&d, ground_keys[i].byte), msg);
  }
}

void test_every_other_byte_is_no_key_and_leaves_the_decoder_in_the_ground_state(
    void) {
  for (unsigned b = 0; b < 256; b++) {
    if (b == 0x1B || ground_key(b) != KEY_NONE)
      continue;
    keys_init(&d);
    char msg[32];
    snprintf(msg, sizeof msg, "byte 0x%02X", b);
    TEST_ASSERT_EQUAL_INT_MESSAGE(KEY_NONE, keys_feed(&d, (UB)b), msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(KEY_LEFT, keys_feed(&d, 'a'), msg);
  }
}

static const struct {
  const char *seq;
  Key key;
} sequences[] = {
    // Arrow keys in the CSI and SS3 forms, with and without parameters.
    {"\x1b[D", KEY_LEFT},
    {"\x1b[C", KEY_RIGHT},
    {"\x1b[1;5D", KEY_LEFT},
    {"\x1b[1;5C", KEY_RIGHT},
    {"\x1b[ D", KEY_LEFT}, // An intermediate byte before the final one.
    {"\x1bOD", KEY_LEFT},
    {"\x1bOC", KEY_RIGHT},
    // Other finals end the sequence without a key, even when the final byte
    // is a game letter.
    {"\x1b[A", KEY_NONE},
    {"\x1b[q", KEY_NONE},
    {"\x1b[1;5q", KEY_NONE},
    {"\x1b[?25h", KEY_NONE},
    {"\x1bOA", KEY_NONE},
    {"\x1bOq", KEY_NONE},
    // Aborts by a control or a high byte; the byte itself is not a key.
    {"\x1b[\n", KEY_NONE},
    {"\x1b[\x7f", KEY_NONE},
    {"\x1b[\x80", KEY_NONE},
    {"\x1b[1;\x01", KEY_NONE},
    // An ESC inside a sequence starts a new one.
    {"\x1b[\x1b[D", KEY_LEFT},
    {"\x1b[1;\x1bOC", KEY_RIGHT},
    {"\x1bO\x1b[D", KEY_LEFT},
    // ESC followed by a byte that opens no sequence: the byte is handled as
    // an ordinary one.
    {"\x1bq", KEY_QUIT},
    {"\x1b ", KEY_START},
    {"\x1b"
     "a",
     KEY_LEFT},
    {"\x1bx", KEY_NONE},
    {"\x1b\x1bq", KEY_QUIT},
    {"\x1b\x1b[C", KEY_RIGHT},
};

void test_escape_sequences_decode_to_arrows_and_the_decoder_returns_to_ground(
    void) {
  for (size_t i = 0; i < COUNT(sequences); i++) {
    keys_init(&d);
    char msg[48];
    snprintf(msg, sizeof msg, "sequence #%zu", i);
    TEST_ASSERT_EQUAL_INT_MESSAGE(sequences[i].key, feed(sequences[i].seq),
                                  msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(KEY_LEFT, keys_feed(&d, 'a'), msg);
  }
}

void test_a_lone_escape_waits_silently_for_more_bytes(void) {
  TEST_ASSERT_EQUAL_INT(KEY_NONE, keys_feed(&d, 0x1B));
  TEST_ASSERT_EQUAL_INT(KEY_NONE, keys_feed(&d, 0x1B));
  TEST_ASSERT_EQUAL_INT(KEY_NONE, keys_feed(&d, '['));
  TEST_ASSERT_EQUAL_INT(KEY_RIGHT, keys_feed(&d, 'C'));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_the_documented_letters_and_whitespace_are_game_keys);
  RUN_TEST(
      test_every_other_byte_is_no_key_and_leaves_the_decoder_in_the_ground_state);
  RUN_TEST(
      test_escape_sequences_decode_to_arrows_and_the_decoder_returns_to_ground);
  RUN_TEST(test_a_lone_escape_waits_silently_for_more_bytes);
  return UNITY_END();
}
