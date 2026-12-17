/* Copyright 2026 Google Inc. All Rights Reserved.

   Distributed under MIT license.
   See file LICENSE for detail or copy at https://opensource.org/licenses/MIT
*/

/* Regression tests for null-pointer handling in public WOFF2 entry points. */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <string>
#include <vector>

#include "woff2/decode.h"
#include "woff2/encode.h"
#include "woff2/output.h"

namespace woff2 {
namespace {

#define EXPECT_TRUE(cond)                                                 \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "FAIL %s:%d: expected true: %s\n", __FILE__,        \
              __LINE__, #cond);                                           \
      return false;                                                       \
    }                                                                     \
  } while (0)

#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))

#define EXPECT_EQ(a, b)                                                   \
  do {                                                                    \
    if ((a) != (b)) {                                                     \
      fprintf(stderr, "FAIL %s:%d: expected %s == %s\n", __FILE__,        \
              __LINE__, #a, #b);                                          \
      return false;                                                       \
    }                                                                     \
  } while (0)

// Minimal valid 1-glyph SFNT (glyf, head, loca).
std::vector<uint8_t> MakeMinimalTtf() {
  return {
      0x00, 0x01, 0x00, 0x00,  // flavor
      0x00, 0x03,              // num_tables
      0x00, 0x20,              // search_range
      0x00, 0x01,              // entry_selector
      0x00, 0x10,              // range_shift
      0x67, 0x6c, 0x79, 0x66,  // glyf tag
      0x00, 0x00, 0x00, 0x00,  // glyf checksum
      0x00, 0x00, 0x00, 0x3c,  // glyf offset
      0x00, 0x00, 0x00, 0x10,  // glyf length
      0x68, 0x65, 0x61, 0x64,  // head tag
      0x00, 0x00, 0x00, 0x00,  // head checksum
      0x00, 0x00, 0x00, 0x4c,  // head offset
      0x00, 0x00, 0x00, 0x36,  // head length
      0x6c, 0x6f, 0x63, 0x61,  // loca tag
      0x00, 0x00, 0x00, 0x00,  // loca checksum
      0x00, 0x00, 0x00, 0x84,  // loca offset
      0x00, 0x00, 0x00, 0x04,  // loca length
      0x00, 0x01, 0x00, 0x00,  // glyf data
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x30, 0x00,
      0x00, 0x01, 0x00, 0x00,  // head data
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00,
      0x5f, 0x0f, 0x3c, 0xf5,
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x08,  // loca data
  };
}

bool TestComputeWOFF2FinalSizeNullArgs() {
  EXPECT_EQ(ComputeWOFF2FinalSize(nullptr, 0), 0u);
  EXPECT_EQ(ComputeWOFF2FinalSize(nullptr, 64), 0u);
  return true;
}

bool TestConvertWOFF2ToTTFNullArgs(const std::vector<uint8_t>& woff2) {
  const size_t final_size = ComputeWOFF2FinalSize(woff2.data(), woff2.size());
  EXPECT_TRUE(final_size > 0u);

  // WOFF2Out* overload
  EXPECT_FALSE(ConvertWOFF2ToTTF(woff2.data(), woff2.size(), nullptr));
  std::string out_str;
  WOFF2StringOut str_out(&out_str);
  EXPECT_FALSE(ConvertWOFF2ToTTF(nullptr, 0, &str_out));
  EXPECT_FALSE(ConvertWOFF2ToTTF(nullptr, 64, &str_out));
  EXPECT_FALSE(ConvertWOFF2ToTTF(nullptr, 64, nullptr));

  // Fixed memory buffer overload
  std::vector<uint8_t> out_buf(final_size);
  EXPECT_FALSE(ConvertWOFF2ToTTF(nullptr, 0, woff2.data(), woff2.size()));
  EXPECT_FALSE(
      ConvertWOFF2ToTTF(nullptr, final_size, woff2.data(), woff2.size()));
  EXPECT_FALSE(ConvertWOFF2ToTTF(out_buf.data(), out_buf.size(), nullptr, 0));
  EXPECT_FALSE(ConvertWOFF2ToTTF(out_buf.data(), out_buf.size(), nullptr, 64));
  return true;
}

bool TestConvertTTFToWOFF2NullArgs(const std::vector<uint8_t>& ttf) {
  const size_t cap = MaxWOFF2CompressedSize(ttf.data(), ttf.size());
  std::vector<uint8_t> out(cap);
  size_t len = cap;

  EXPECT_FALSE(ConvertTTFToWOFF2(nullptr, 0, out.data(), &len));
  EXPECT_EQ(len, cap);
  EXPECT_FALSE(ConvertTTFToWOFF2(nullptr, 64, out.data(), &len));
  EXPECT_EQ(len, cap);
  EXPECT_FALSE(ConvertTTFToWOFF2(ttf.data(), ttf.size(), nullptr, &len));
  EXPECT_EQ(len, cap);
  EXPECT_FALSE(ConvertTTFToWOFF2(ttf.data(), ttf.size(), out.data(), nullptr));

  WOFF2Params params;
  EXPECT_FALSE(ConvertTTFToWOFF2(nullptr, 64, out.data(), &len, params));
  EXPECT_EQ(len, cap);
  EXPECT_FALSE(
      ConvertTTFToWOFF2(ttf.data(), ttf.size(), nullptr, &len, params));
  EXPECT_EQ(len, cap);
  EXPECT_FALSE(
      ConvertTTFToWOFF2(ttf.data(), ttf.size(), out.data(), nullptr, params));
  return true;
}

bool TestWOFF2OutNullAndZeroLength() {
  const uint8_t sample[4] = {1, 2, 3, 4};

  WOFF2MemoryOut null_nonzero(nullptr, 16);
  EXPECT_FALSE(null_nonzero.Write(sample, 4));
  EXPECT_FALSE(null_nonzero.Write(sample, 0, 4));
  EXPECT_FALSE(null_nonzero.Write(sample, 0, 0));
  EXPECT_EQ(null_nonzero.Size(), 0u);

  WOFF2MemoryOut null_zero(nullptr, 0);
  EXPECT_TRUE(null_zero.Write(nullptr, 0));
  EXPECT_TRUE(null_zero.Write(nullptr, 0, 0));
  EXPECT_FALSE(null_zero.Write(sample, 1));
  EXPECT_EQ(null_zero.Size(), 0u);

  uint8_t small_buf[8] = {};
  WOFF2MemoryOut valid_mem(small_buf, sizeof(small_buf));
  EXPECT_TRUE(valid_mem.Write(nullptr, 0));
  EXPECT_TRUE(valid_mem.Write(nullptr, 0, 0));
  EXPECT_FALSE(valid_mem.Write(nullptr, 4));
  EXPECT_FALSE(valid_mem.Write(nullptr, 0, 4));
  EXPECT_EQ(valid_mem.Size(), 0u);

  WOFF2StringOut null_str(nullptr);
  EXPECT_FALSE(null_str.Write(sample, 4));
  EXPECT_FALSE(null_str.Write(sample, 0, 4));
  EXPECT_FALSE(null_str.Write(nullptr, 0));
  EXPECT_EQ(null_str.Size(), 0u);

  std::string str;
  WOFF2StringOut valid_str(&str);
  EXPECT_TRUE(valid_str.Write(nullptr, 0));
  EXPECT_TRUE(valid_str.Write(nullptr, 0, 0));
  EXPECT_FALSE(valid_str.Write(nullptr, 4));
  EXPECT_FALSE(valid_str.Write(nullptr, 0, 4));
  EXPECT_EQ(valid_str.Size(), 0u);
  return true;
}

}  // namespace
}  // namespace woff2

int main() {
  const std::vector<uint8_t> ttf = woff2::MakeMinimalTtf();
  size_t woff2_len = woff2::MaxWOFF2CompressedSize(ttf.data(), ttf.size());
  std::vector<uint8_t> woff2(woff2_len);
  if (!woff2::ConvertTTFToWOFF2(ttf.data(), ttf.size(), woff2.data(),
                                &woff2_len)) {
    fprintf(stderr, "FAIL: could not encode test fixture to WOFF2\n");
    return 1;
  }
  woff2.resize(woff2_len);

  if (!woff2::TestComputeWOFF2FinalSizeNullArgs() ||
      !woff2::TestConvertWOFF2ToTTFNullArgs(woff2) ||
      !woff2::TestConvertTTFToWOFF2NullArgs(ttf) ||
      !woff2::TestWOFF2OutNullAndZeroLength()) {
    return 1;
  }
  printf("All null_args_test checks passed.\n");
  return 0;
}
