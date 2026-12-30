/* Copyright 2026 Google Inc. All Rights Reserved.

   Distributed under MIT license.
   See file LICENSE for detail or copy at https://opensource.org/licenses/MIT
*/

/* Regression tests for glyph normalization buffer bounds. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <string>
#include <vector>

#include "font.h"
#include "normalize.h"
#include "table_tags.h"
#include "woff2_common.h"
#include "woff2/decode.h"
#include "woff2/encode.h"
#include "woff2/output.h"

namespace woff2 {
namespace {

void WriteU16BE(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v >> 8);
  p[1] = static_cast<uint8_t>(v);
}

void WriteU32BE(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v >> 24);
  p[1] = static_cast<uint8_t>(v >> 16);
  p[2] = static_cast<uint8_t>(v >> 8);
  p[3] = static_cast<uint8_t>(v);
}

// Builds a synthetic SFNT containing |num_expanding_glyphs| 16-byte simple
// glyphs (with OVERLAP_SIMPLE | REPEAT so StoreGlyph expands each from 16B to
// 17B, padded to 20B) followed by |num_trailing_empty_glyphs| 0-byte glyphs.
std::vector<uint8_t> BuildExpandingGlyphsSfnt(
    size_t num_expanding_glyphs, size_t num_trailing_empty_glyphs) {
  constexpr size_t kGlyphInputLen = 16;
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

  const uint32_t dir_len = kSfntHeaderSize + 3 * kSfntEntrySize;
  const uint32_t glyf_off = dir_len;
  const uint32_t head_off = glyf_off + glyf_len;
  const uint32_t loca_off = head_off + head_len;
  std::vector<uint8_t> sfnt(loca_off + loca_len, 0);

  WriteU32BE(&sfnt[0], 0x00010000u);  // sfntVersion
  WriteU16BE(&sfnt[4], 3);            // numTables

  auto write_entry = [&](size_t idx, uint32_t tag, uint32_t off, uint32_t len) {
    const size_t e = kSfntHeaderSize + idx * kSfntEntrySize;
    WriteU32BE(&sfnt[e + 0], tag);
    WriteU32BE(&sfnt[e + 8], off);
    WriteU32BE(&sfnt[e + 12], len);
  };
  write_entry(0, kGlyfTableTag, glyf_off, glyf_len);
  write_entry(1, kHeadTableTag, head_off, head_len);
  write_entry(2, kLocaTableTag, loca_off, loca_len);

  for (size_t i = 0; i < num_expanding_glyphs; ++i) {
    std::copy(kExpandingGlyph16, kExpandingGlyph16 + kGlyphInputLen,
              sfnt.begin() + glyf_off + i * kGlyphInputLen);
    WriteU16BE(&sfnt[loca_off + i * 2],
               static_cast<uint16_t>((i * kGlyphInputLen) / 2));
  }
  const uint16_t end_word_off = static_cast<uint16_t>(glyf_len / 2);
  for (size_t i = num_expanding_glyphs; i <= num_glyphs; ++i) {
    WriteU16BE(&sfnt[loca_off + i * 2], end_word_off);
  }
  return sfnt;
}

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

bool TestFailsCleanlyWhenExpandedGlyphsExceedAllocatedBuffer() {
  // 54 * 16B = 864B input glyf -> NormalizeGlyphs allocates
  // floor(1.1 * 864) + 2 * 54 = 1058B. Each glyph expands to 17B (20B padded),
  // so glyph 53 starts at glyf_offset = 53 * 20 = 1060 > 1058.
  const std::vector<uint8_t> sfnt = BuildExpandingGlyphsSfnt(54, 0);
  Font font;
  EXPECT_TRUE(ReadFont(sfnt.data(), sfnt.size(), &font));
  EXPECT_FALSE(NormalizeFont(&font));

  for (int allow_transforms = 0; allow_transforms <= 1; ++allow_transforms) {
    const size_t max_size = MaxWOFF2CompressedSize(sfnt.data(), sfnt.size());
    std::vector<uint8_t> woff2_out(max_size, 0);
    size_t woff2_len = max_size;
    WOFF2Params params;
    params.brotli_quality = 1;
    params.allow_transforms = (allow_transforms != 0);
    EXPECT_FALSE(ConvertTTFToWOFF2(sfnt.data(), sfnt.size(), woff2_out.data(),
                                   &woff2_len, params));
  }
  return true;
}

bool TestSucceedsWithTrailingEmptyGlyphsPastAllocatedBuffer() {
  // 53 * 16B + 10 empty glyphs -> 848B input glyf, 63 glyphs ->
  // max_normalized_glyf_size = floor(1.1 * 848) + 2 * 63 = 1058B. Glyph 52
  // writes 17B at offset 1040 and Round4 advances glyf_offset to 1060 > 1058;
  // trailing empty glyphs must still succeed without underflow, OOB pointer
  // arithmetic, or downstream OOB reads during checksum/serialization.
  const std::vector<uint8_t> sfnt = BuildExpandingGlyphsSfnt(53, 10);
  Font font;
  EXPECT_TRUE(ReadFont(sfnt.data(), sfnt.size(), &font));
  EXPECT_TRUE(NormalizeFont(&font));
  const Font::Table* glyf = font.FindTable(kGlyfTableTag);
  EXPECT_TRUE(glyf != nullptr);
  EXPECT_EQ(glyf->length, 1060u);
  EXPECT_EQ(glyf->buffer.size(), 1060u);
  EXPECT_EQ(glyf->data, glyf->buffer.data());
  // Verify trailing alignment padding bytes were zero-initialized on resize.
  EXPECT_EQ(glyf->buffer[1057], 0);
  EXPECT_EQ(glyf->buffer[1058], 0);
  EXPECT_EQ(glyf->buffer[1059], 0);

  // Full encode + decode round-trip with both allow_transforms=false and true
  // exercises FixChecksums, TransformGlyfAndLocaTables, StoreBytes, and Brotli.
  for (int allow_transforms = 0; allow_transforms <= 1; ++allow_transforms) {
    const size_t max_size = MaxWOFF2CompressedSize(sfnt.data(), sfnt.size());
    std::vector<uint8_t> woff2_out(max_size, 0);
    size_t woff2_len = max_size;
    WOFF2Params params;
    params.brotli_quality = 1;
    params.allow_transforms = (allow_transforms != 0);
    EXPECT_TRUE(ConvertTTFToWOFF2(sfnt.data(), sfnt.size(), woff2_out.data(),
                                  &woff2_len, params));

    std::string decoded;
    WOFF2StringOut out(&decoded);
    EXPECT_TRUE(ConvertWOFF2ToTTF(woff2_out.data(), woff2_len, &out));
  }
  return true;
}

bool TestSucceedsWithSingleExpandingGlyphPaddedPastAllocation() {
  // 1 * 16B -> floor(1.1 * 16) + 2 = 19B allocated; glyph 0 writes 17B and
  // Round4 advances glyf_offset to 20 > 19.
  const std::vector<uint8_t> sfnt = BuildExpandingGlyphsSfnt(1, 0);
  Font font;
  EXPECT_TRUE(ReadFont(sfnt.data(), sfnt.size(), &font));
  EXPECT_TRUE(NormalizeFont(&font));
  const Font::Table* glyf = font.FindTable(kGlyfTableTag);
  EXPECT_TRUE(glyf != nullptr);
  EXPECT_EQ(glyf->length, 20u);
  EXPECT_EQ(glyf->buffer.size(), 20u);
  return true;
}

bool TestSucceedsWithZeroGlyphs() {
  const std::vector<uint8_t> sfnt = BuildExpandingGlyphsSfnt(0, 0);
  Font font;
  EXPECT_TRUE(ReadFont(sfnt.data(), sfnt.size(), &font));
  EXPECT_TRUE(NormalizeFont(&font));
  const Font::Table* glyf = font.FindTable(kGlyfTableTag);
  EXPECT_TRUE(glyf != nullptr);
  EXPECT_EQ(glyf->length, 0u);
  EXPECT_EQ(glyf->buffer.size(), 0u);
  return true;
}

bool TestFailedCollectionNormalizationDoesNotDangleSharedDsig() {
  // 2-font TTC v1.0 where both sub-fonts share a 'DSIG' table, and Font 0 has
  // 'glyf' without 'loca' so NormalizeFontCollection fails on Font 0.
  const uint32_t font0_dir = 20;
  const uint32_t font0_dir_len = kSfntHeaderSize + 3 * kSfntEntrySize;  // 60
  const uint32_t font1_dir = font0_dir + font0_dir_len;                 // 80
  const uint32_t font1_dir_len = kSfntHeaderSize + 2 * kSfntEntrySize;  // 44
  const uint32_t dsig_off = font1_dir + font1_dir_len;                  // 124
  const uint32_t dsig_len = 4;
  const uint32_t head_off = dsig_off + dsig_len;  // 128
  const uint32_t head_len = 52;
  const uint32_t glyf_off = head_off + head_len;  // 180
  const uint32_t glyf_len = 16;
  std::vector<uint8_t> ttc(glyf_off + glyf_len, 0);

  WriteU32BE(&ttc[0], kTtcFontFlavor);
  WriteU32BE(&ttc[4], 0x00010000);  // version 1.0
  WriteU32BE(&ttc[8], 2);           // numFonts = 2
  WriteU32BE(&ttc[12], font0_dir);
  WriteU32BE(&ttc[16], font1_dir);

  auto write_entry = [&](uint32_t entry_off, uint32_t tag, uint32_t off,
                         uint32_t len) {
    WriteU32BE(&ttc[entry_off + 0], tag);
    WriteU32BE(&ttc[entry_off + 8], off);
    WriteU32BE(&ttc[entry_off + 12], len);
  };

  // Font 0 directory: DSIG, glyf, head (no loca -> normalization fails).
  WriteU32BE(&ttc[font0_dir + 0], 0x00010000);
  WriteU16BE(&ttc[font0_dir + 4], 3);
  write_entry(font0_dir + kSfntHeaderSize + 0 * kSfntEntrySize, kDsigTableTag,
              dsig_off, dsig_len);
  write_entry(font0_dir + kSfntHeaderSize + 1 * kSfntEntrySize, kGlyfTableTag,
              glyf_off, glyf_len);
  write_entry(font0_dir + kSfntHeaderSize + 2 * kSfntEntrySize, kHeadTableTag,
              head_off, head_len);

  // Font 1 directory: shared DSIG and shared head.
  WriteU32BE(&ttc[font1_dir + 0], 0x00010000);
  WriteU16BE(&ttc[font1_dir + 4], 2);
  write_entry(font1_dir + kSfntHeaderSize + 0 * kSfntEntrySize, kDsigTableTag,
              dsig_off, dsig_len);
  write_entry(font1_dir + kSfntHeaderSize + 1 * kSfntEntrySize, kHeadTableTag,
              head_off, head_len);

  FontCollection collection;
  EXPECT_TRUE(ReadFontCollection(ttc.data(), ttc.size(), &collection));
  EXPECT_TRUE(collection.fonts[1].FindTable(kDsigTableTag) != nullptr);
  EXPECT_TRUE(collection.fonts[1].FindTable(kDsigTableTag)->IsReused());

  EXPECT_FALSE(NormalizeFontCollection(&collection));
  EXPECT_TRUE(collection.fonts[0].FindTable(kDsigTableTag) == nullptr);
  EXPECT_TRUE(collection.fonts[1].FindTable(kDsigTableTag) == nullptr);

  const size_t out_size = FontCollectionFileSize(collection);
  std::vector<uint8_t> out(out_size);
  EXPECT_TRUE(WriteFontCollection(collection, out.data(), out.size()));
  return true;
}

bool TestFailedMiddleSubfontNormalizationDoesNotDangleSharedDsig() {
  // 3-font TTC v1.0 where all three sub-fonts share a 'DSIG' table; Font 0
  // normalizes cleanly, Font 1 fails (missing 'head'), and Font 2 is never
  // reached by per-font normalization.
  const uint32_t font0_dir = 24;
  const uint32_t font0_dir_len = kSfntHeaderSize + 2 * kSfntEntrySize;  // 44
  const uint32_t font1_dir = font0_dir + font0_dir_len;                 // 68
  const uint32_t font1_dir_len = kSfntHeaderSize + 1 * kSfntEntrySize;  // 28
  const uint32_t font2_dir = font1_dir + font1_dir_len;                 // 96
  const uint32_t font2_dir_len = kSfntHeaderSize + 2 * kSfntEntrySize;  // 44
  const uint32_t dsig_off = font2_dir + font2_dir_len;                  // 140
  const uint32_t dsig_len = 4;
  const uint32_t head_off = dsig_off + dsig_len;  // 144
  const uint32_t head_len = 52;
  std::vector<uint8_t> ttc(head_off + head_len, 0);

  WriteU32BE(&ttc[0], kTtcFontFlavor);
  WriteU32BE(&ttc[4], 0x00010000);  // version 1.0
  WriteU32BE(&ttc[8], 3);           // numFonts = 3
  WriteU32BE(&ttc[12], font0_dir);
  WriteU32BE(&ttc[16], font1_dir);
  WriteU32BE(&ttc[20], font2_dir);

  auto write_entry = [&](uint32_t entry_off, uint32_t tag, uint32_t off,
                         uint32_t len) {
    WriteU32BE(&ttc[entry_off + 0], tag);
    WriteU32BE(&ttc[entry_off + 8], off);
    WriteU32BE(&ttc[entry_off + 12], len);
  };

  // Font 0: DSIG + head (normalizes cleanly).
  WriteU32BE(&ttc[font0_dir + 0], 0x00010000);
  WriteU16BE(&ttc[font0_dir + 4], 2);
  write_entry(font0_dir + kSfntHeaderSize + 0 * kSfntEntrySize, kDsigTableTag,
              dsig_off, dsig_len);
  write_entry(font0_dir + kSfntHeaderSize + 1 * kSfntEntrySize, kHeadTableTag,
              head_off, head_len);

  // Font 1: shared DSIG only (no head -> MakeEditableBuffer fails).
  WriteU32BE(&ttc[font1_dir + 0], 0x00010000);
  WriteU16BE(&ttc[font1_dir + 4], 1);
  write_entry(font1_dir + kSfntHeaderSize + 0 * kSfntEntrySize, kDsigTableTag,
              dsig_off, dsig_len);

  // Font 2: shared DSIG + shared head.
  WriteU32BE(&ttc[font2_dir + 0], 0x00010000);
  WriteU16BE(&ttc[font2_dir + 4], 2);
  write_entry(font2_dir + kSfntHeaderSize + 0 * kSfntEntrySize, kDsigTableTag,
              dsig_off, dsig_len);
  write_entry(font2_dir + kSfntHeaderSize + 1 * kSfntEntrySize, kHeadTableTag,
              head_off, head_len);

  FontCollection collection;
  EXPECT_TRUE(ReadFontCollection(ttc.data(), ttc.size(), &collection));
  EXPECT_TRUE(collection.fonts[1].FindTable(kDsigTableTag) != nullptr);
  EXPECT_TRUE(collection.fonts[1].FindTable(kDsigTableTag)->IsReused());
  EXPECT_TRUE(collection.fonts[2].FindTable(kDsigTableTag) != nullptr);
  EXPECT_TRUE(collection.fonts[2].FindTable(kDsigTableTag)->IsReused());

  EXPECT_FALSE(NormalizeFontCollection(&collection));
  EXPECT_TRUE(collection.fonts[0].FindTable(kDsigTableTag) == nullptr);
  EXPECT_TRUE(collection.fonts[1].FindTable(kDsigTableTag) == nullptr);
  EXPECT_TRUE(collection.fonts[2].FindTable(kDsigTableTag) == nullptr);

  const size_t out_size = FontCollectionFileSize(collection);
  std::vector<uint8_t> out(out_size);
  EXPECT_TRUE(WriteFontCollection(collection, out.data(), out.size()));
  return true;
}

bool TestWritesNormalizedFontWithEmptyGlyfTable() {
  for (size_t num_empty_glyphs : {size_t{0}, size_t{3}}) {
    const std::vector<uint8_t> sfnt =
        BuildExpandingGlyphsSfnt(0, num_empty_glyphs);
    Font font;
    EXPECT_TRUE(ReadFont(sfnt.data(), sfnt.size(), &font));
    EXPECT_TRUE(NormalizeFont(&font));
    const Font::Table* glyf = font.FindTable(kGlyfTableTag);
    EXPECT_TRUE(glyf != nullptr);
    EXPECT_EQ(glyf->length, 0u);
    EXPECT_EQ(glyf->data, nullptr);

    std::vector<uint8_t> out(FontFileSize(font), 0);
    EXPECT_TRUE(WriteFont(font, out.data(), out.size()));

    Font roundtripped;
    EXPECT_TRUE(ReadFont(out.data(), out.size(), &roundtripped));
    const Font::Table* rt_glyf = roundtripped.FindTable(kGlyfTableTag);
    EXPECT_TRUE(rt_glyf != nullptr);
    EXPECT_EQ(rt_glyf->length, 0u);
    EXPECT_EQ(NumGlyphs(roundtripped), static_cast<int>(num_empty_glyphs));
  }
  return true;
}

bool TestWriteFontRejectsNonEmptyTableWithNullData() {
  const std::vector<uint8_t> sfnt = BuildExpandingGlyphsSfnt(0, 0);
  Font font;
  EXPECT_TRUE(ReadFont(sfnt.data(), sfnt.size(), &font));
  EXPECT_TRUE(NormalizeFont(&font));
  Font::Table* glyf = font.FindTable(kGlyfTableTag);
  EXPECT_TRUE(glyf != nullptr);
  glyf->length = 4;
  glyf->data = nullptr;

  std::vector<uint8_t> out(FontFileSize(font), 0);
  EXPECT_FALSE(WriteFont(font, out.data(), out.size()));
  return true;
}

bool TestWriteFontCollectionRejectsUndersizedBuffer() {
  // Three sub-fonts sharing one 'head' table at offset 28. Serializing
  // needs the 24-byte TTC header plus three 28-byte directories, 108
  // bytes in all, even though the table data ends at byte 80.
  std::vector<uint8_t> ttc(108, 0);
  WriteU32BE(&ttc[0], kTtcFontFlavor);
  WriteU32BE(&ttc[4], 0x00010000);
  WriteU32BE(&ttc[8], 3);
  WriteU32BE(&ttc[12], 24);
  WriteU32BE(&ttc[16], 52);
  WriteU32BE(&ttc[20], 80);
  for (int i = 0; i < 3; i++) {
    const size_t dir = 24 + 28 * i;
    WriteU32BE(&ttc[dir], 0x00010000);
    WriteU16BE(&ttc[dir + 4], 1);
    WriteU32BE(&ttc[dir + 12], kHeadTableTag);
    WriteU32BE(&ttc[dir + 20], 28);
    WriteU32BE(&ttc[dir + 24], 52);
  }

  FontCollection collection;
  EXPECT_TRUE(ReadFontCollection(ttc.data(), ttc.size(), &collection));
  EXPECT_EQ(FontCollectionFileSize(collection), 108u);

  std::vector<uint8_t> out(108, 0);
  EXPECT_TRUE(WriteFontCollection(collection, out.data(), out.size()));
  EXPECT_FALSE(WriteFontCollection(collection, out.data(), 107));
  EXPECT_FALSE(WriteFontCollection(collection, out.data(), 80));
  EXPECT_FALSE(WriteFontCollection(collection, NULL, 108));
  return true;
}

}  // namespace
}  // namespace woff2

int main() {
  if (!woff2::TestFailsCleanlyWhenExpandedGlyphsExceedAllocatedBuffer()) {
    return 1;
  }
  if (!woff2::TestSucceedsWithTrailingEmptyGlyphsPastAllocatedBuffer()) {
    return 1;
  }
  if (!woff2::TestSucceedsWithSingleExpandingGlyphPaddedPastAllocation()) {
    return 1;
  }
  if (!woff2::TestSucceedsWithZeroGlyphs()) {
    return 1;
  }
  if (!woff2::TestFailedCollectionNormalizationDoesNotDangleSharedDsig()) {
    return 1;
  }
  if (!woff2::TestFailedMiddleSubfontNormalizationDoesNotDangleSharedDsig()) {
    return 1;
  }
  if (!woff2::TestWritesNormalizedFontWithEmptyGlyfTable()) {
    return 1;
  }
  if (!woff2::TestWriteFontRejectsNonEmptyTableWithNullData()) {
    return 1;
  }
  if (!woff2::TestWriteFontCollectionRejectsUndersizedBuffer()) {
    return 1;
  }
  printf("All normalize_test checks passed.\n");
  return 0;
}
