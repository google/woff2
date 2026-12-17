/* Copyright 2026 Google Inc. All Rights Reserved.

   Distributed under MIT license.
   See file LICENSE for detail or copy at https://opensource.org/licenses/MIT
*/

/* Regression tests for 32-bit offset overflow and >4 GiB output truncation in
   WOFF2 decoding. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "table_tags.h"
#include "woff2_common.h"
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

void AppendU16BE(std::vector<uint8_t>* out, uint16_t v) {
  out->push_back(static_cast<uint8_t>(v >> 8));
  out->push_back(static_cast<uint8_t>(v));
}

void AppendU32BE(std::vector<uint8_t>* out, uint32_t v) {
  out->push_back(static_cast<uint8_t>(v >> 24));
  out->push_back(static_cast<uint8_t>(v >> 16));
  out->push_back(static_cast<uint8_t>(v >> 8));
  out->push_back(static_cast<uint8_t>(v));
}

void AppendBase128(std::vector<uint8_t>* out, uint32_t value) {
  if (value < 128) {
    out->push_back(static_cast<uint8_t>(value));
    return;
  }
  std::vector<uint8_t> bytes;
  bytes.push_back(static_cast<uint8_t>(value & 0x7fu));
  value >>= 7;
  while (value > 0) {
    bytes.push_back(static_cast<uint8_t>((value & 0x7fu) | 0x80u));
    value >>= 7;
  }
  for (auto it = bytes.rbegin(); it != bytes.rend(); ++it) {
    out->push_back(*it);
  }
}

std::vector<uint8_t> BuildSingleHeadSfnt(
    const std::vector<uint8_t>& tail_payload) {
  constexpr uint32_t kHeadSize = 52;
  const uint32_t total_len =
      kHeadSize + static_cast<uint32_t>(tail_payload.size());
  const uint32_t header_size =
      static_cast<uint32_t>(kSfntHeaderSize) +
      static_cast<uint32_t>(kSfntEntrySize);
  std::vector<uint8_t> sfnt(header_size + total_len, 0);
  sfnt[1] = 0x01;  // flavor = 0x00010000
  sfnt[5] = 0x01;  // numTables = 1
  const uint32_t tag = kHeadTableTag;
  sfnt[12] = static_cast<uint8_t>(tag >> 24);
  sfnt[13] = static_cast<uint8_t>(tag >> 16);
  sfnt[14] = static_cast<uint8_t>(tag >> 8);
  sfnt[15] = static_cast<uint8_t>(tag);
  sfnt[23] = static_cast<uint8_t>(header_size);
  sfnt[24] = static_cast<uint8_t>(total_len >> 24);
  sfnt[25] = static_cast<uint8_t>(total_len >> 16);
  sfnt[26] = static_cast<uint8_t>(total_len >> 8);
  sfnt[27] = static_cast<uint8_t>(total_len);
  if (!tail_payload.empty()) {
    std::memcpy(sfnt.data() + header_size + kHeadSize, tail_payload.data(),
                tail_payload.size());
  }
  return sfnt;
}

bool CompressPayloadAsBrotli(const std::vector<uint8_t>& tail_payload,
                             std::vector<uint8_t>* brotli_out) {
  const std::vector<uint8_t> sfnt = BuildSingleHeadSfnt(tail_payload);
  const uint32_t total_len = 52u + static_cast<uint32_t>(tail_payload.size());
  WOFF2Params params;
  params.brotli_quality = 1;
  params.allow_transforms = false;
  std::vector<uint8_t> woff2(MaxWOFF2CompressedSize(sfnt.data(), sfnt.size()),
                             0);
  size_t woff2_len = woff2.size();
  EXPECT_TRUE(ConvertTTFToWOFF2(sfnt.data(), sfnt.size(), woff2.data(),
                                &woff2_len, params));
  const uint32_t comp_len = (static_cast<uint32_t>(woff2[20]) << 24) |
                            (static_cast<uint32_t>(woff2[21]) << 16) |
                            (static_cast<uint32_t>(woff2[22]) << 8) |
                            static_cast<uint32_t>(woff2[23]);
  size_t len_bytes = 0;
  uint32_t v = total_len;
  do {
    ++len_bytes;
    v >>= 7;
  } while (v > 0);
  const size_t stream_offset = 48u + 1u + len_bytes;
  EXPECT_TRUE(stream_offset + comp_len <= woff2_len);
  brotli_out->assign(woff2.begin() + stream_offset,
                     woff2.begin() + stream_offset + comp_len);
  return true;
}

std::vector<uint8_t> BuildMinimalTransformedHmtxPayload() {
  // Uncompressed tail stream following 52B 'head':
  // - transformed glyf (42B: 1 empty glyph, index_format=0)
  // - hhea (36B, numOfHMetrics=1 at bytes 34..35)
  // - transformed hmtx (5B: flags=0x02, advanceWidth=1, lsb=0)
  std::vector<uint8_t> payload(42 + 36, 0);
  payload[5] = 1;
  payload[11] = 2;
  payload[31] = 4;
  payload[42 + 35] = 1;
  payload.push_back(0x02);
  payload.push_back(0x00);
  payload.push_back(0x01);
  payload.push_back(0x00);
  payload.push_back(0x00);
  return payload;
}

std::vector<uint8_t> BuildTransformedHmtxWoff2(
    uint32_t hmtx_orig_length, const std::vector<uint8_t>& brotli_stream) {
  std::vector<uint8_t> out;
  AppendU32BE(&out, kWoff2Signature);
  AppendU32BE(&out, 0x00010000u);  // flavor
  AppendU32BE(&out, 0);            // length filled at end
  AppendU16BE(&out, 5);            // numTables: head, glyf, loca, hhea, hmtx
  AppendU16BE(&out, 0);            // reserved
  AppendU32BE(&out, 0);            // totalSfntSize
  AppendU32BE(&out, static_cast<uint32_t>(brotli_stream.size()));
  AppendU16BE(&out, 1);  // majorVersion
  AppendU16BE(&out, 0);  // minorVersion
  for (int i = 0; i < 5; ++i) {
    AppendU32BE(&out, 0);  // meta + priv fields
  }

  // head: untransformed (flags 0x3f), origLength=52
  out.push_back(0x3f);
  AppendU32BE(&out, kHeadTableTag);
  AppendBase128(&out, 52);

  // glyf: transformed (version 0 -> flags 0x3f), origLength=0,
  // transformLength=42
  out.push_back(0x3f);
  AppendU32BE(&out, kGlyfTableTag);
  AppendBase128(&out, 0);
  AppendBase128(&out, 42);

  // loca: transformed (version 0 -> flags 0x3f), origLength=4,
  // transformLength=0
  out.push_back(0x3f);
  AppendU32BE(&out, kLocaTableTag);
  AppendBase128(&out, 4);
  AppendBase128(&out, 0);

  // hhea: untransformed (flags 0x3f), origLength=36
  out.push_back(0x3f);
  AppendU32BE(&out, kHheaTableTag);
  AppendBase128(&out, 36);

  // hmtx: transformed (version 1 -> flags 0x7f), origLength=hmtx_orig_length,
  // transformLength=5
  out.push_back(0x7f);
  AppendU32BE(&out, kHmtxTableTag);
  AppendBase128(&out, hmtx_orig_length);
  AppendBase128(&out, 5);

  out.insert(out.end(), brotli_stream.begin(), brotli_stream.end());
  while ((out.size() & 3u) != 0) {
    out.push_back(0);
  }
  const uint32_t total_len = static_cast<uint32_t>(out.size());
  out[8] = static_cast<uint8_t>(total_len >> 24);
  out[9] = static_cast<uint8_t>(total_len >> 16);
  out[10] = static_cast<uint8_t>(total_len >> 8);
  out[11] = static_cast<uint8_t>(total_len);
  return out;
}

class MockLargeWoff2Out : public WOFF2Out {
 public:
  explicit MockLargeWoff2Out(size_t initial_size, size_t window_size = 4096)
      : size_(initial_size), low_window_(window_size, 0) {}

  bool Write(const void* buf, size_t n) override {
    return Write(buf, size_, n);
  }

  bool Write(const void* buf, size_t offset, size_t n) override {
    if (offset > std::numeric_limits<size_t>::max() - n) {
      return false;
    }
    if (offset < low_window_.size()) {
      const size_t copy_len = std::min(n, low_window_.size() - offset);
      std::memcpy(low_window_.data() + offset, buf, copy_len);
    }
    size_ = std::max(size_, offset + n);
    return true;
  }

  size_t Size() override { return size_; }

  const std::vector<uint8_t>& low_window() const { return low_window_; }

 private:
  size_t size_;
  std::vector<uint8_t> low_window_;
};

bool TestRejectsDstOffsetPlusDstLength32BitWraparound() {
  const std::vector<uint8_t> payload = BuildMinimalTransformedHmtxPayload();
  EXPECT_EQ(payload.size(), 83u);

  std::vector<uint8_t> brotli_stream;
  EXPECT_TRUE(CompressPayloadAsBrotli(payload, &brotli_stream));

  // Baseline valid origLength=4 decodes cleanly (hmtx dst_offset=184, out=188).
  {
    const std::vector<uint8_t> valid =
        BuildTransformedHmtxWoff2(4u, brotli_stream);
    std::string decoded;
    WOFF2StringOut out(&decoded);
    EXPECT_TRUE(ConvertWOFF2ToTTF(valid.data(), valid.size(), &out));
    EXPECT_EQ(decoded.size(), 188u);
  }

  const uint32_t bad_orig_lens[] = {5u, 0xFFFFFF48u, 0xFFFFFF8Cu, 0xFFFFFFFFu};
  for (uint32_t bad_orig_len : bad_orig_lens) {
    const std::vector<uint8_t> bad =
        BuildTransformedHmtxWoff2(bad_orig_len, brotli_stream);
    std::string decoded;
    WOFF2StringOut out(&decoded);
    EXPECT_FALSE(ConvertWOFF2ToTTF(bad.data(), bad.size(), &out));
  }
  return true;
}

bool TestRejectsWoff2OutSizeExceedingUint32Max() {
#if SIZE_MAX > UINT32_MAX
  const std::vector<uint8_t> sfnt_1 = BuildSingleHeadSfnt({});
  WOFF2Params params;
  params.brotli_quality = 1;
  params.allow_transforms = false;
  std::vector<uint8_t> woff2_1(
      MaxWOFF2CompressedSize(sfnt_1.data(), sfnt_1.size()), 0);
  size_t woff2_1_len = woff2_1.size();
  EXPECT_TRUE(ConvertTTFToWOFF2(sfnt_1.data(), sfnt_1.size(), woff2_1.data(),
                                &woff2_1_len, params));
  woff2_1.resize(woff2_1_len);

  // Control: starting at 0 succeeds (header=28B, total=80B).
  {
    MockLargeWoff2Out ok_out(0);
    EXPECT_TRUE(ConvertWOFF2ToTTF(woff2_1.data(), woff2_1.size(), &ok_out));
    EXPECT_EQ(ok_out.Size(), 80u);
  }

  // Starting >= 4 GiB must fail without writing head.checkSumAdjustment to the
  // truncated low offset.
  const size_t extras[] = {0u, 100u};
  for (size_t extra : extras) {
    const size_t initial_size = (static_cast<size_t>(1) << 32) + extra;
    MockLargeWoff2Out over_4gb(initial_size);
    EXPECT_FALSE(ConvertWOFF2ToTTF(woff2_1.data(), woff2_1.size(), &over_4gb));
    const size_t truncated_adj_off = extra + 28u + 8u;
    EXPECT_EQ(over_4gb.low_window()[truncated_adj_off + 0], 0);
    EXPECT_EQ(over_4gb.low_window()[truncated_adj_off + 1], 0);
    EXPECT_EQ(over_4gb.low_window()[truncated_adj_off + 2], 0);
    EXPECT_EQ(over_4gb.low_window()[truncated_adj_off + 3], 0);
  }

  // Crossing 4 GiB while writing untransformed 'head' must also fail.
  {
    const size_t initial_just_under = (static_cast<size_t>(1) << 32) - 28u - 16u;
    MockLargeWoff2Out cross_4gb(initial_just_under);
    EXPECT_FALSE(ConvertWOFF2ToTTF(woff2_1.data(), woff2_1.size(), &cross_4gb));
  }

  // Crossing 4 GiB inside ReconstructGlyf must also fail.
  {
    std::vector<uint8_t> brotli_stream;
    EXPECT_TRUE(CompressPayloadAsBrotli(BuildMinimalTransformedHmtxPayload(),
                                        &brotli_stream));
    const std::vector<uint8_t> woff2_glyf =
        BuildTransformedHmtxWoff2(4u, brotli_stream);

    MockLargeWoff2Out ok_glyf(0);
    EXPECT_TRUE(
        ConvertWOFF2ToTTF(woff2_glyf.data(), woff2_glyf.size(), &ok_glyf));

    const size_t initial_before_glyf_cross =
        (static_cast<size_t>(1) << 32) - 92u - 52u - 2u;
    MockLargeWoff2Out cross_glyf(initial_before_glyf_cross);
    EXPECT_FALSE(
        ConvertWOFF2ToTTF(woff2_glyf.data(), woff2_glyf.size(), &cross_glyf));
  }

  auto build_expanding_glyphs_sfnt = [](size_t num_expanding_glyphs,
                                        size_t num_trailing_empty_glyphs) {
    const size_t kGlyphInputLen = 16;
    const uint8_t kExpandingGlyph16[kGlyphInputLen] = {
        0x00, 0x01,                                      // numberOfContours = 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // bbox
        0x00, 0x02,  // endPtsOfContours[0] = 2 (3 points)
        0x00, 0x00,  // instructionLength = 0
        0x79, 0x02,  // ONCURVE|REPEAT|XREPEATSIGN|YREPEATSIGN|OVERLAP_SIMPLE x3
    };
    const size_t num_glyphs = num_expanding_glyphs + num_trailing_empty_glyphs;
    const uint32_t glyf_len =
        static_cast<uint32_t>(num_expanding_glyphs * kGlyphInputLen);
    const uint32_t head_len = 52;
    const uint32_t loca_len = static_cast<uint32_t>((num_glyphs + 1) * 2);
    const uint32_t dir_len =
        static_cast<uint32_t>(kSfntHeaderSize) +
        3u * static_cast<uint32_t>(kSfntEntrySize);
    const uint32_t glyf_off = dir_len;
    const uint32_t head_off = glyf_off + glyf_len;
    const uint32_t loca_off = head_off + head_len;

    std::vector<uint8_t> sfnt(loca_off + loca_len, 0);
    auto put_u16 = [](uint8_t* p, uint16_t v) {
      p[0] = static_cast<uint8_t>(v >> 8);
      p[1] = static_cast<uint8_t>(v);
    };
    auto put_u32 = [](uint8_t* p, uint32_t v) {
      p[0] = static_cast<uint8_t>(v >> 24);
      p[1] = static_cast<uint8_t>(v >> 16);
      p[2] = static_cast<uint8_t>(v >> 8);
      p[3] = static_cast<uint8_t>(v);
    };
    put_u32(&sfnt[0], 0x00010000u);
    put_u16(&sfnt[4], 3);
    auto put_entry = [&](size_t idx, uint32_t tag, uint32_t off, uint32_t len) {
      uint8_t* e = &sfnt[kSfntHeaderSize + idx * kSfntEntrySize];
      put_u32(&e[0], tag);
      put_u32(&e[8], off);
      put_u32(&e[12], len);
    };
    put_entry(0, kGlyfTableTag, glyf_off, glyf_len);
    put_entry(1, kHeadTableTag, head_off, head_len);
    put_entry(2, kLocaTableTag, loca_off, loca_len);

    for (size_t i = 0; i < num_expanding_glyphs; ++i) {
      std::memcpy(&sfnt[glyf_off + i * kGlyphInputLen], kExpandingGlyph16,
                  kGlyphInputLen);
      put_u16(&sfnt[loca_off + i * 2],
              static_cast<uint16_t>((i * kGlyphInputLen) / 2));
    }
    const uint16_t end_word_off = static_cast<uint16_t>(glyf_len / 2);
    for (size_t i = num_expanding_glyphs; i <= num_glyphs; ++i) {
      put_u16(&sfnt[loca_off + i * 2], end_word_off);
    }
    return sfnt;
  };

  // StoreLoca crossing 4 GiB inside ReconstructGlyf must fail.
  {
    const std::vector<uint8_t> sfnt_2empty = build_expanding_glyphs_sfnt(0, 2);
    WOFF2Params tx_params;
    tx_params.brotli_quality = 1;
    tx_params.allow_transforms = true;
    std::vector<uint8_t> woff2_2empty(
        MaxWOFF2CompressedSize(sfnt_2empty.data(), sfnt_2empty.size()), 0);
    size_t woff2_2empty_len = woff2_2empty.size();
    EXPECT_TRUE(ConvertTTFToWOFF2(sfnt_2empty.data(), sfnt_2empty.size(),
                                  woff2_2empty.data(), &woff2_2empty_len,
                                  tx_params));
    woff2_2empty.resize(woff2_2empty_len);

    MockLargeWoff2Out ok_empty(0);
    EXPECT_TRUE(ConvertWOFF2ToTTF(woff2_2empty.data(), woff2_2empty.size(),
                                  &ok_empty));

    const size_t initial_before_loca_cross =
        (static_cast<size_t>(1) << 32) - 60u - 4u;
    MockLargeWoff2Out cross_loca(initial_before_loca_cross);
    EXPECT_FALSE(ConvertWOFF2ToTTF(woff2_2empty.data(), woff2_2empty.size(),
                                   &cross_loca));
    EXPECT_TRUE(cross_loca.Size() >
                static_cast<size_t>(std::numeric_limits<uint32_t>::max()));
  }

  // Non-empty glyphs crossing 4 GiB inside the ReconstructGlyf glyph loop
  // (2 glyphs -> cur_out_size > UINT32_MAX on glyph 1) and at glyf_end
  // (1 glyph -> glyf_end > UINT32_MAX after glyph 0).
  const size_t glyph_counts[] = {1u, 2u};
  for (size_t num_glyphs : glyph_counts) {
    const std::vector<uint8_t> sfnt_g =
        build_expanding_glyphs_sfnt(num_glyphs, 0);
    WOFF2Params tx_params;
    tx_params.brotli_quality = 1;
    tx_params.allow_transforms = true;
    std::vector<uint8_t> woff2_g(
        MaxWOFF2CompressedSize(sfnt_g.data(), sfnt_g.size()), 0);
    size_t woff2_g_len = woff2_g.size();
    EXPECT_TRUE(ConvertTTFToWOFF2(sfnt_g.data(), sfnt_g.size(), woff2_g.data(),
                                  &woff2_g_len, tx_params));
    woff2_g.resize(woff2_g_len);

    const size_t initial_before_glyf_cross =
        (static_cast<size_t>(1) << 32) - 60u - 4u;
    MockLargeWoff2Out cross_glyf(initial_before_glyf_cross);
    EXPECT_FALSE(
        ConvertWOFF2ToTTF(woff2_g.data(), woff2_g.size(), &cross_glyf));
    EXPECT_TRUE(cross_glyf.Size() >
                static_cast<size_t>(std::numeric_limits<uint32_t>::max()));
  }

  // Non-monotonic (shrinking) WOFF2Out::Size() during ReconstructGlyf must fail
  // cleanly rather than underflowing cur_out_size - glyf_start.
  {
    class ShrinkingWoff2Out : public WOFF2Out {
     public:
      bool Write(const void* buf, size_t n) override {
        ++writes_;
        if (writes_ >= 2 && size_ > 0) {
          size_ -= 1;
        } else {
          size_ += n;
        }
        return true;
      }
      bool Write(const void* buf, size_t offset, size_t n) override {
        return true;
      }
      size_t Size() override { return size_; }

     private:
      size_t size_ = 0;
      int writes_ = 0;
    };

    const std::vector<uint8_t> sfnt_g = build_expanding_glyphs_sfnt(2, 0);
    WOFF2Params tx_params;
    tx_params.brotli_quality = 1;
    tx_params.allow_transforms = true;
    std::vector<uint8_t> woff2_g(
        MaxWOFF2CompressedSize(sfnt_g.data(), sfnt_g.size()), 0);
    size_t woff2_g_len = woff2_g.size();
    EXPECT_TRUE(ConvertTTFToWOFF2(sfnt_g.data(), sfnt_g.size(), woff2_g.data(),
                                  &woff2_g_len, tx_params));
    woff2_g.resize(woff2_g_len);

    ShrinkingWoff2Out shrinking_out;
    EXPECT_FALSE(
        ConvertWOFF2ToTTF(woff2_g.data(), woff2_g_len, &shrinking_out));
  }
#endif
  return true;
}

}  // namespace
}  // namespace woff2

int main() {
  if (!woff2::TestRejectsDstOffsetPlusDstLength32BitWraparound()) {
    return 1;
  }
  if (!woff2::TestRejectsWoff2OutSizeExceedingUint32Max()) {
    return 1;
  }
  printf("All woff2_dec_offset_test checks passed.\n");
  return 0;
}
