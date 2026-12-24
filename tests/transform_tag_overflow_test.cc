#include <woff2/decode.h>
#include <woff2/encode.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace {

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

struct TableDirEntry {
  uint32_t tag;
  uint32_t checksum;
  uint32_t offset;
  uint32_t length;
};

void AppendSfntHeader(std::vector<uint8_t>* out, uint32_t flavor,
                      std::vector<TableDirEntry> entries) {
  std::sort(entries.begin(), entries.end(),
            [](const TableDirEntry& a, const TableDirEntry& b) {
              return a.tag < b.tag;
            });
  AppendU32BE(out, flavor);
  AppendU16BE(out, static_cast<uint16_t>(entries.size()));
  AppendU16BE(out, 0);
  AppendU16BE(out, 0);
  AppendU16BE(out, 0);
  for (const auto& e : entries) {
    AppendU32BE(out, e.tag);
    AppendU32BE(out, e.checksum);
    AppendU32BE(out, e.offset);
    AppendU32BE(out, e.length);
  }
}

std::vector<uint8_t> MakeMinimalHeadTable() {
  std::vector<uint8_t> head(56, 0);
  head[1] = 1;     // version 1.0
  head[12] = 0x5F; // magicNumber
  head[13] = 0x0F;
  head[14] = 0x3C;
  head[15] = 0xF5;
  head[18] = 0x03; // unitsPerEm = 1000
  head[19] = 0xE8;
  return head;
}

// Builds a 3-subfont TTC where sub-font 0 defines a 1024-byte table with tag
// (TAG_A ^ 0x80808080) and sub-fonts 1 and 2 each define a unique TAG_A table
// plus a reused reference to (TAG_A ^ 0x80808080). Prior to the fix,
// ComputeTotalTransformLength() counted the high-bit table once while
// ConvertTTFToWOFF2() wrote it once per sub-font referencing TAG_A, causing a
// heap-buffer-overflow write past transform_buf.
std::vector<uint8_t> MakeCollidingHighBitTagTtc() {
  const uint32_t kTagHead = 0x68656164;
  const uint32_t kTagA = 0x41424344;
  const uint32_t kTagAHigh = kTagA ^ 0x80808080u;

  const std::vector<uint8_t> head = MakeMinimalHeadTable();
  const std::vector<uint8_t> big_payload(1024, 0x41);
  const std::vector<uint8_t> tiny(4, 0x42);

  // TTC header: 12 + 3*4 = 24 bytes
  // Font 0: 12 + 2*16 = 44 bytes @ 24
  // Font 1: 12 + 3*16 = 60 bytes @ 68
  // Font 2: 12 + 3*16 = 60 bytes @ 128
  const uint32_t off_f0 = 24;
  const uint32_t off_f1 = 68;
  const uint32_t off_f2 = 128;
  const uint32_t off_head = 188;
  const uint32_t off_big = off_head + static_cast<uint32_t>(head.size());
  const uint32_t off_t1 = off_big + static_cast<uint32_t>(big_payload.size());
  const uint32_t off_t2 = off_t1 + static_cast<uint32_t>(tiny.size());

  std::vector<uint8_t> ttc;
  AppendU32BE(&ttc, 0x74746366); // 'ttcf'
  AppendU32BE(&ttc, 0x00010000);
  AppendU32BE(&ttc, 3);
  AppendU32BE(&ttc, off_f0);
  AppendU32BE(&ttc, off_f1);
  AppendU32BE(&ttc, off_f2);

  AppendSfntHeader(&ttc, 0x00010000, {
      {kTagHead, 0, off_head, 54},
      {kTagAHigh, 0, off_big, static_cast<uint32_t>(big_payload.size())},
  });
  AppendSfntHeader(&ttc, 0x00010000, {
      {kTagHead, 0, off_head, 54},
      {kTagA, 0, off_t1, static_cast<uint32_t>(tiny.size())},
      {kTagAHigh, 0, off_big, static_cast<uint32_t>(big_payload.size())},
  });
  AppendSfntHeader(&ttc, 0x00010000, {
      {kTagHead, 0, off_head, 54},
      {kTagA, 0, off_t2, static_cast<uint32_t>(tiny.size())},
      {kTagAHigh, 0, off_big, static_cast<uint32_t>(big_payload.size())},
  });

  ttc.insert(ttc.end(), head.begin(), head.end());
  ttc.insert(ttc.end(), big_payload.begin(), big_payload.end());
  ttc.insert(ttc.end(), tiny.begin(), tiny.end());
  ttc.insert(ttc.end(), tiny.begin(), tiny.end());
  return ttc;
}

std::vector<uint8_t> MakeSingleFontWithHighBitTag() {
  const uint32_t kTagHead = 0x68656164;
  const uint32_t kTagHigh = 0x80414243;
  const std::vector<uint8_t> head = MakeMinimalHeadTable();
  const std::vector<uint8_t> payload(16, 0x55);

  const uint32_t off_head = 12 + 2 * 16;
  const uint32_t off_payload = off_head + static_cast<uint32_t>(head.size());

  std::vector<uint8_t> ttf;
  AppendSfntHeader(&ttf, 0x00010000, {
      {kTagHead, 0, off_head, 54},
      {kTagHigh, 0, off_payload, static_cast<uint32_t>(payload.size())},
  });
  ttf.insert(ttf.end(), head.begin(), head.end());
  ttf.insert(ttf.end(), payload.begin(), payload.end());
  return ttf;
}

std::vector<uint8_t> MakeValidTwoFontTtc() {
  const uint32_t kTagHead = 0x68656164;
  const uint32_t kTagCustom1 = 0x54535431; // 'TST1'
  const uint32_t kTagCustom2 = 0x54535432; // 'TST2'
  const std::vector<uint8_t> head = MakeMinimalHeadTable();
  const std::vector<uint8_t> d1(16, 0x11);
  const std::vector<uint8_t> d2(16, 0x22);

  const uint32_t off_f0 = 20;
  const uint32_t off_f1 = 20 + 12 + 2 * 16;
  const uint32_t off_head = off_f1 + 12 + 2 * 16;
  const uint32_t off_d1 = off_head + static_cast<uint32_t>(head.size());
  const uint32_t off_d2 = off_d1 + static_cast<uint32_t>(d1.size());

  std::vector<uint8_t> ttc;
  AppendU32BE(&ttc, 0x74746366);
  AppendU32BE(&ttc, 0x00010000);
  AppendU32BE(&ttc, 2);
  AppendU32BE(&ttc, off_f0);
  AppendU32BE(&ttc, off_f1);

  AppendSfntHeader(&ttc, 0x00010000, {
      {kTagHead, 0, off_head, 54},
      {kTagCustom1, 0, off_d1, static_cast<uint32_t>(d1.size())},
  });
  AppendSfntHeader(&ttc, 0x00010000, {
      {kTagHead, 0, off_head, 54},
      {kTagCustom2, 0, off_d2, static_cast<uint32_t>(d2.size())},
  });
  ttc.insert(ttc.end(), head.begin(), head.end());
  ttc.insert(ttc.end(), d1.begin(), d1.end());
  ttc.insert(ttc.end(), d2.begin(), d2.end());
  return ttc;
}

bool ExpectReject(const char* name, const std::vector<uint8_t>& input,
                  bool allow_transforms) {
  size_t out_size = woff2::MaxWOFF2CompressedSize(input.data(), input.size());
  std::vector<uint8_t> out(out_size);
  woff2::WOFF2Params params;
  params.allow_transforms = allow_transforms;
  if (woff2::ConvertTTFToWOFF2(input.data(), input.size(), out.data(),
                               &out_size, params)) {
    std::fprintf(stderr, "FAIL: %s (allow_transforms=%d) unexpectedly succeeded\n",
                 name, allow_transforms ? 1 : 0);
    return false;
  }
  return true;
}

bool ExpectValidRoundtrip(const char* name, const std::vector<uint8_t>& input) {
  size_t out_size = woff2::MaxWOFF2CompressedSize(input.data(), input.size());
  std::vector<uint8_t> out(out_size);
  woff2::WOFF2Params params;
  params.allow_transforms = true;
  if (!woff2::ConvertTTFToWOFF2(input.data(), input.size(), out.data(),
                                &out_size, params)) {
    std::fprintf(stderr, "FAIL: %s failed to encode\n", name);
    return false;
  }
  size_t final_size = woff2::ComputeWOFF2FinalSize(out.data(), out_size);
  std::string decoded(final_size, 0);
  woff2::WOFF2StringOut woff_out(&decoded);
  if (!woff2::ConvertWOFF2ToTTF(out.data(), out_size, &woff_out)) {
    std::fprintf(stderr, "FAIL: %s failed to decode\n", name);
    return false;
  }
  return true;
}

}  // namespace

int main() {
  const std::vector<uint8_t> colliding_ttc = MakeCollidingHighBitTagTtc();
  if (!ExpectReject("colliding_high_bit_ttc", colliding_ttc, true)) {
    return EXIT_FAILURE;
  }
  if (!ExpectReject("colliding_high_bit_ttc", colliding_ttc, false)) {
    return EXIT_FAILURE;
  }

  const std::vector<uint8_t> single_high_bit = MakeSingleFontWithHighBitTag();
  if (!ExpectReject("single_high_bit_ttf", single_high_bit, true)) {
    return EXIT_FAILURE;
  }

  const std::vector<uint8_t> valid_ttc = MakeValidTwoFontTtc();
  if (!ExpectValidRoundtrip("valid_two_font_ttc", valid_ttc)) {
    return EXIT_FAILURE;
  }

  std::printf("PASS: transform_tag_overflow_test\n");
  return EXIT_SUCCESS;
}
