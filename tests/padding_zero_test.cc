#include <woff2/encode.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

uint32_t ReadU32BE(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) |
         (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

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

size_t Pad4(size_t n) { return (n + 3) & ~static_cast<size_t>(3); }

std::vector<uint8_t> MakeSingleTableHeadTtf(size_t head_len, uint32_t seed) {
  std::vector<uint8_t> head(head_len);
  uint32_t state = seed;
  for (size_t i = 0; i < head_len; ++i) {
    state = state * 1664525u + 1013904223u;
    head[i] = static_cast<uint8_t>(state >> 24);
  }
  head[12] = 0x5F;
  head[13] = 0x0F;
  head[14] = 0x3C;
  head[15] = 0xF5;

  std::vector<uint8_t> ttf;
  AppendU32BE(&ttf, 0x00010000);
  AppendU16BE(&ttf, 1);   // numTables
  AppendU16BE(&ttf, 16);  // searchRange
  AppendU16BE(&ttf, 0);   // entrySelector
  AppendU16BE(&ttf, 0);   // rangeShift
  AppendU32BE(&ttf, 0x68656164);  // 'head'
  AppendU32BE(&ttf, 0);           // checksum
  AppendU32BE(&ttf, 28);          // offset
  AppendU32BE(&ttf, static_cast<uint32_t>(head.size()));
  ttf.insert(ttf.end(), head.begin(), head.end());
  while (ttf.size() % 4 != 0) {
    ttf.push_back(0);
  }
  return ttf;
}

}  // namespace

int main() {
  constexpr uint8_t kSentinel = 0xAA;

  for (int m = 0; m < 2; ++m) {
    const bool with_metadata = (m == 1);
    size_t saw_padding = 0;
    for (size_t head_len = 54; head_len <= 62; ++head_len) {
      std::vector<uint8_t> ttf = MakeSingleTableHeadTtf(
          head_len, static_cast<uint32_t>(0x12345u + head_len));
      woff2::WOFF2Params params;
      if (with_metadata) {
        params.extended_metadata = "<metadata version=\"1.0\"/>";
      }
      size_t cap = woff2::MaxWOFF2CompressedSize(
          ttf.data(), ttf.size(), params.extended_metadata);
      std::vector<uint8_t> out(cap, kSentinel);
      size_t out_len = cap;
      if (!woff2::ConvertTTFToWOFF2(ttf.data(), ttf.size(), out.data(),
                                    &out_len, params)) {
        std::fprintf(stderr, "ConvertTTFToWOFF2 failed (head_len=%zu)\n",
                     head_len);
        return 1;
      }
      if (out_len < 50) {
        std::fprintf(stderr, "Unexpected short WOFF2 output: %zu\n", out_len);
        return 1;
      }
      uint32_t total_compressed_size = ReadU32BE(out.data() + 20);
      size_t compressed_end = 48 + 2 + total_compressed_size;
      size_t padded_end = Pad4(compressed_end);
      if (padded_end > out_len) {
        std::fprintf(stderr, "padded_end (%zu) > out_len (%zu)\n",
                     padded_end, out_len);
        return 1;
      }
      if (with_metadata) {
        uint32_t meta_offset = ReadU32BE(out.data() + 28);
        if (meta_offset != padded_end) {
          std::fprintf(stderr, "meta_offset (%u) != padded_end (%zu)\n",
                       meta_offset, padded_end);
          return 1;
        }
      } else if (out_len != padded_end) {
        std::fprintf(stderr, "out_len (%zu) != padded_end (%zu)\n",
                     out_len, padded_end);
        return 1;
      }
      if (padded_end > compressed_end) {
        ++saw_padding;
        for (size_t i = compressed_end; i < padded_end; ++i) {
          if (out[i] != 0x00) {
            std::fprintf(stderr,
                         "Leaked non-zero WOFF2 padding byte 0x%02x at offset "
                         "%zu (with_metadata=%d, head_len=%zu)\n",
                         out[i], i, m, head_len);
            return 1;
          }
        }
      }
    }
    if (saw_padding == 0) {
      std::fprintf(stderr, "Did not exercise non-zero padding (meta=%d)\n", m);
      return 1;
    }
  }

  std::printf("padding_zero_test PASSED\n");
  return 0;
}
