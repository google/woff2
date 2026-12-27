/* Copyright 2026 Google Inc. All Rights Reserved.

   Distributed under MIT license.
   See file LICENSE for detail or copy at https://opensource.org/licenses/MIT
*/

/* Decodes fonts whose hmtx table is transformed while glyf and loca are not. */

#include <stdint.h>
#include <stdio.h>

#include <string>
#include <vector>

#include <brotli/encode.h>

#include "table_tags.h"
#include "variable_length.h"
#include "woff2_common.h"
#include "woff2/decode.h"
#include "woff2/output.h"

namespace {

typedef std::vector<uint8_t> Bytes;

struct TestTable {
  uint32_t tag;
  uint8_t transform_version;
  uint32_t orig_length;
  Bytes data;
};

void AppendU16(Bytes* out, uint32_t v) {
  out->push_back(static_cast<uint8_t>(v >> 8));
  out->push_back(static_cast<uint8_t>(v));
}

void AppendU32(Bytes* out, uint32_t v) {
  AppendU16(out, v >> 16);
  AppendU16(out, v);
}

void AppendBase128(Bytes* out, uint32_t v) {
  uint8_t buf[5];
  size_t len = 0;
  woff2::StoreBase128(v, &len, buf);
  out->insert(out->end(), buf, buf + len);
}

// Three glyphs with xMin 50, none (empty glyph) and -30.
std::vector<TestTable> BuildTables(bool long_loca) {
  Bytes glyf(24, 0);
  glyf[3] = 50;
  glyf[14] = 0xFF;
  glyf[15] = 0xE2;
  Bytes head(54, 0);
  head[51] = long_loca ? 1 : 0;
  Bytes hhea(36, 0);
  hhea[35] = 2;  // numberOfHMetrics
  // Both lsb arrays are omitted, only the two advance widths are stored.
  const Bytes hmtx = {0x03, 0x01, 0xF4, 0x02, 0x58};
  Bytes loca;
  for (uint32_t offset : {0, 12, 12, 24}) {
    if (long_loca) {
      AppendU32(&loca, offset);
    } else {
      AppendU16(&loca, offset / 2);
    }
  }
  const Bytes maxp = {0x00, 0x00, 0x50, 0x00, 0x00, 0x03};
  const uint32_t loca_length = static_cast<uint32_t>(loca.size());
  return {{woff2::kGlyfTableTag, 3, 24, glyf},
          {woff2::kHeadTableTag, 0, 54, head},
          {woff2::kHheaTableTag, 0, 36, hhea},
          {woff2::kHmtxTableTag, 1, 10, hmtx},
          {woff2::kLocaTableTag, 3, loca_length, loca},
          {woff2::kMaxpTableTag, 0, 6, maxp}};
}

Bytes BuildWoff2(const std::vector<TestTable>& tables) {
  Bytes directory;
  Bytes payload;
  for (const TestTable& table : tables) {
    directory.push_back(0x3f | (table.transform_version << 6));
    AppendU32(&directory, table.tag);
    AppendBase128(&directory, table.orig_length);
    if (table.tag == woff2::kHmtxTableTag) {
      AppendBase128(&directory, static_cast<uint32_t>(table.data.size()));
    }
    payload.insert(payload.end(), table.data.begin(), table.data.end());
  }

  size_t compressed_size = BrotliEncoderMaxCompressedSize(payload.size());
  Bytes compressed(compressed_size);
  if (!BrotliEncoderCompress(BROTLI_DEFAULT_QUALITY, BROTLI_DEFAULT_WINDOW,
                             BROTLI_MODE_FONT, payload.size(), payload.data(),
                             &compressed_size, compressed.data())) {
    return Bytes();
  }

  const uint32_t length =
      static_cast<uint32_t>(48 + directory.size() + compressed_size + 3) & ~3u;
  Bytes out;
  AppendU32(&out, woff2::kWoff2Signature);
  AppendU32(&out, 0x00010000);
  AppendU32(&out, length);
  AppendU16(&out, static_cast<uint32_t>(tables.size()));
  AppendU16(&out, 0);  // reserved
  AppendU32(&out, 0);  // totalSfntSize
  AppendU32(&out, static_cast<uint32_t>(compressed_size));
  out.resize(48, 0);
  out.insert(out.end(), directory.begin(), directory.end());
  out.insert(out.end(), compressed.begin(),
             compressed.begin() + compressed_size);
  out.resize(length, 0);
  return out;
}

bool Decode(const std::vector<TestTable>& tables, std::string* ttf) {
  const Bytes font = BuildWoff2(tables);
  woff2::WOFF2StringOut out(ttf);
  return woff2::ConvertWOFF2ToTTF(font.data(), font.size(), &out);
}

uint32_t ReadU32(const std::string& s, size_t offset) {
  uint32_t v = 0;
  for (size_t i = 0; i < 4; ++i) {
    v = (v << 8) | static_cast<uint8_t>(s[offset + i]);
  }
  return v;
}

bool TestReconstructsHmtx(bool long_loca) {
  std::string ttf;
  if (!Decode(BuildTables(long_loca), &ttf)) {
    fprintf(stderr, "FAIL: decode failed (long_loca=%d)\n", long_loca);
    return false;
  }
  // Advance widths 500 and 600, side bearings 50, 0 and -30.
  const std::string expected("\x01\xF4\x00\x32\x02\x58\x00\x00\xFF\xE2", 10);
  for (size_t entry = 12; entry < 12 + 6 * 16; entry += 16) {
    if (ReadU32(ttf, entry) == woff2::kHmtxTableTag) {
      if (ttf.substr(ReadU32(ttf, entry + 8), ReadU32(ttf, entry + 12)) ==
          expected) {
        return true;
      }
    }
  }
  fprintf(stderr, "FAIL: wrong hmtx (long_loca=%d)\n", long_loca);
  return false;
}

bool TestRejectsBadTables() {
  std::vector<TestTable> short_loca = BuildTables(false);
  short_loca[4].data.resize(6);
  short_loca[4].orig_length = 6;

  std::vector<TestTable> descending_loca = BuildTables(false);
  descending_loca[4].data[3] = 12;
  descending_loca[4].data[5] = 6;

  std::vector<TestTable> offset_past_glyf = BuildTables(false);
  offset_past_glyf[4].data[5] = 100;
  offset_past_glyf[4].data[7] = 200;

  std::vector<TestTable> no_maxp = BuildTables(false);
  no_maxp.pop_back();

  for (const auto& tables :
       {short_loca, descending_loca, offset_past_glyf, no_maxp}) {
    std::string ttf;
    if (Decode(tables, &ttf)) {
      fprintf(stderr, "FAIL: malformed font was accepted\n");
      return false;
    }
  }
  return true;
}

}  // namespace

int main() {
  if (!TestReconstructsHmtx(false) || !TestReconstructsHmtx(true) ||
      !TestRejectsBadTables()) {
    return 1;
  }
  printf("hmtx_only_transform_test PASSED\n");
  return 0;
}
