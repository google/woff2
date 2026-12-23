#include <woff2/decode.h>
#include <woff2/encode.h>

#include <cstdint>
#include <cstdio>
#include <string>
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

std::vector<uint8_t> MakeHeadTable() {
  std::vector<uint8_t> head(54, 0);
  head[12] = 0x5F;
  head[13] = 0x0F;
  head[14] = 0x3C;
  head[15] = 0xF5;
  return head;
}

std::vector<uint8_t> MakeTwoTableTtf() {
  std::vector<uint8_t> head = MakeHeadTable();
  std::vector<uint8_t> name(12, 0x22);

  std::vector<uint8_t> ttf;
  AppendU32BE(&ttf, 0x00010000);
  AppendU16BE(&ttf, 2);   // numTables
  AppendU16BE(&ttf, 32);  // searchRange
  AppendU16BE(&ttf, 1);   // entrySelector
  AppendU16BE(&ttf, 0);   // rangeShift

  const uint32_t head_offset = 12 + 2 * 16;  // 44
  const uint32_t name_offset = head_offset + 56;  // 100

  AppendU32BE(&ttf, 0x68656164);  // 'head'
  AppendU32BE(&ttf, 0);
  AppendU32BE(&ttf, head_offset);
  AppendU32BE(&ttf, static_cast<uint32_t>(head.size()));

  AppendU32BE(&ttf, 0x6E616D65);  // 'name'
  AppendU32BE(&ttf, 0);
  AppendU32BE(&ttf, name_offset);
  AppendU32BE(&ttf, static_cast<uint32_t>(name.size()));

  ttf.insert(ttf.end(), head.begin(), head.end());
  ttf.push_back(0);
  ttf.push_back(0);
  ttf.insert(ttf.end(), name.begin(), name.end());
  return ttf;
}

std::vector<uint8_t> MakeTwoFontTtc() {
  std::vector<uint8_t> head = MakeHeadTable();
  std::vector<uint8_t> name(12, 0x33);

  const uint32_t font0_offset = 20;
  const uint32_t font1_offset = font0_offset + 12 + 2 * 16;  // 64
  const uint32_t head_offset = font1_offset + 12 + 2 * 16;   // 108
  const uint32_t name_offset = head_offset + 56;             // 164

  std::vector<uint8_t> ttc;
  AppendU32BE(&ttc, 0x74746366);  // 'ttcf'
  AppendU32BE(&ttc, 0x00010000);  // version 1.0
  AppendU32BE(&ttc, 2);           // numFonts
  AppendU32BE(&ttc, font0_offset);
  AppendU32BE(&ttc, font1_offset);

  for (int f = 0; f < 2; ++f) {
    AppendU32BE(&ttc, 0x00010000);
    AppendU16BE(&ttc, 2);   // numTables
    AppendU16BE(&ttc, 32);  // searchRange
    AppendU16BE(&ttc, 1);   // entrySelector
    AppendU16BE(&ttc, 0);   // rangeShift

    AppendU32BE(&ttc, 0x68656164);  // 'head'
    AppendU32BE(&ttc, 0);
    AppendU32BE(&ttc, head_offset);
    AppendU32BE(&ttc, static_cast<uint32_t>(head.size()));

    AppendU32BE(&ttc, 0x6E616D65);  // 'name'
    AppendU32BE(&ttc, 0);
    AppendU32BE(&ttc, name_offset);
    AppendU32BE(&ttc, static_cast<uint32_t>(name.size()));
  }

  ttc.insert(ttc.end(), head.begin(), head.end());
  ttc.push_back(0);
  ttc.push_back(0);
  ttc.insert(ttc.end(), name.begin(), name.end());
  return ttc;
}

bool EncodeToWoff2(const std::vector<uint8_t>& font,
                   std::vector<uint8_t>* out) {
  woff2::WOFF2Params params;
  params.allow_transforms = false;
  size_t cap = woff2::MaxWOFF2CompressedSize(font.data(), font.size());
  out->assign(cap, 0);
  size_t out_len = cap;
  if (!woff2::ConvertTTFToWOFF2(font.data(), font.size(), out->data(),
                                &out_len, params)) {
    return false;
  }
  out->resize(out_len);
  return true;
}

}  // namespace

int main() {
  // 1. Single-font WOFF2 with duplicate table tags must be rejected.
  {
    std::vector<uint8_t> ttf = MakeTwoTableTtf();
    std::vector<uint8_t> woff2;
    if (!EncodeToWoff2(ttf, &woff2)) {
      std::fprintf(stderr, "Failed to encode single-font TTF\n");
      return 1;
    }
    // Table directory at offset 48: [flag=1 ('head'), len=54], [flag=5 ('name'), len=12].
    if (woff2.size() <= 52 || woff2[48] != 1 || woff2[50] != 5) {
      std::fprintf(stderr, "Unexpected single-font WOFF2 table directory\n");
      return 1;
    }
    std::string valid_out;
    woff2::WOFF2StringOut valid_stream(&valid_out);
    if (!woff2::ConvertWOFF2ToTTF(woff2.data(), woff2.size(), &valid_stream)) {
      std::fprintf(stderr, "Valid single-font WOFF2 failed to decode\n");
      return 1;
    }

    woff2[50] = 1;  // Change second table tag from 'name' to duplicate 'head'.
    std::string dup_out;
    woff2::WOFF2StringOut dup_stream(&dup_out);
    if (woff2::ConvertWOFF2ToTTF(woff2.data(), woff2.size(), &dup_stream)) {
      std::fprintf(stderr, "Duplicate table tag in single-font WOFF2 was accepted\n");
      return 1;
    }
  }

  // 2. TTC WOFF2 with duplicate table tags in a subfont must be rejected,
  //    while distinct subfonts sharing the same table tags must still decode.
  {
    std::vector<uint8_t> ttc = MakeTwoFontTtc();
    std::vector<uint8_t> woff2;
    if (!EncodeToWoff2(ttc, &woff2)) {
      std::fprintf(stderr, "Failed to encode TTC\n");
      return 1;
    }
    // Header (48) + 2 table entries (4) + TTC version (4) + numFonts (1)
    // + font0 (numTables=1, flavor=4, indices=2) = 64.
    // font1 starts at 64: numTables (64), flavor (65..68), idx0 (69), idx1 (70).
    if (woff2.size() <= 71 || woff2[69] != 0 || woff2[70] != 1) {
      std::fprintf(stderr, "Unexpected TTC WOFF2 collection directory\n");
      return 1;
    }
    std::string valid_out;
    woff2::WOFF2StringOut valid_stream(&valid_out);
    if (!woff2::ConvertWOFF2ToTTF(woff2.data(), woff2.size(), &valid_stream)) {
      std::fprintf(stderr, "Valid TTC WOFF2 failed to decode\n");
      return 1;
    }

    woff2[70] = 0;  // Duplicate table index 0 ('head') in second TTC subfont.
    std::string dup_out;
    woff2::WOFF2StringOut dup_stream(&dup_out);
    if (woff2::ConvertWOFF2ToTTF(woff2.data(), woff2.size(), &dup_stream)) {
      std::fprintf(stderr, "Duplicate table tag in TTC subfont was accepted\n");
      return 1;
    }
  }

  std::printf("duplicate_tag_test PASSED\n");
  return 0;
}
