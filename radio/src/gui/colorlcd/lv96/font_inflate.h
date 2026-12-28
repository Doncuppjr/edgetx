#pragma once

#include <stdint.h>

// Raw RFC 1951 blocks generated at build time. The destination font buffer
// doubles as the history window. No allocation or per-glyph decoding.
namespace fontinflate {
struct Input {
  const uint8_t* src;
  unsigned left;
  uint32_t bits = 0;
  unsigned count = 0;
  bool valid = true;

  unsigned take(unsigned n)
  {
    while (count < n) {
      if (!left) {
        valid = false;
        return 0;
      }
      bits |= uint32_t(*src++) << count;
      --left;
      count += 8;
    }
    unsigned result = bits & ((1u << n) - 1);
    bits >>= n;
    count -= n;
    return result;
  }
};

template<unsigned N>
struct Tree {
  uint16_t counts[16];
  uint16_t symbols[N];

  bool build(const uint8_t* lengths, unsigned n)
  {
    unsigned offsets[16] = {};
    for (auto& c : counts) c = 0;
    for (unsigned i = 0; i < n; ++i)
      if (lengths[i]) ++counts[lengths[i]];
    int available = 1;
    for (unsigned i = 1; i <= 15; ++i) {
      available = available * 2 - counts[i];
      if (available < 0) return false;
      offsets[i] = offsets[i - 1] + counts[i - 1];
    }
    for (unsigned i = 0; i < n; ++i)
      if (lengths[i]) symbols[offsets[lengths[i]]++] = i;
    return true;
  }

  unsigned read(Input& in) const
  {
    unsigned rank = 0, offset = 0;
    for (unsigned len = 1; len <= 15; ++len) {
      rank = 2 * rank + in.take(1);
      if (rank < counts[len]) return symbols[offset + rank];
      rank -= counts[len];
      offset += counts[len];
    }
    in.valid = false;
    return 0;
  }
};

struct Tables {
  Tree<288> literal;
  Tree<32> distance;
  uint8_t lengths[320];

  bool init(Input& in, unsigned type)
  {
    if (type == 1) {
      for (unsigned i = 0; i < 288; ++i)
        lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
      for (unsigned i = 288; i < 320; ++i) lengths[i] = 5;
      return literal.build(lengths, 288) && distance.build(lengths + 288, 32);
    }
    static constexpr uint8_t order[] =
        {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    unsigned nl = 257 + in.take(5);
    unsigned nd = 1 + in.take(5);
    unsigned nc = 4 + in.take(4);
    if (nl > 286) return false;
    for (unsigned i = 0; i < 19; ++i)
      lengths[order[i]] = i < nc ? in.take(3) : 0;
    // Reuse the distance tree for the code-length alphabet.
    if (!distance.build(lengths, 19)) return false;
    unsigned pos = 0;
    while (pos < nl + nd) {
      unsigned sym = distance.read(in);
      if (!in.valid || (sym == 16 && !pos)) return false;
      unsigned repeat = sym < 16 ? 1 : sym == 16 ? 3 + in.take(2) :
                        sym == 17 ? 3 + in.take(3) : 11 + in.take(7);
      unsigned value = sym < 16 ? sym : sym == 16 ? lengths[pos - 1] : 0;
      if (repeat > nl + nd - pos) return false;
      while (repeat--) lengths[pos++] = value;
    }
    return in.valid && lengths[256] && literal.build(lengths, nl) &&
           distance.build(lengths + nl, nd);
  }
};

template<class Output>
static bool decode(const uint8_t* src, unsigned bytes, Output out, unsigned size)
{
  // Font construction runs serially on the UI thread. Keep tables off its stack.
  static Tables tables;
  Input in{src, bytes};
  unsigned pos = 0;
  bool last;
  do {
    last = in.take(1);
    unsigned type = in.take(2);
    if (!in.valid || type == 3) return false;
    if (type == 0) {
      in.take(in.count);
      unsigned n = in.take(16);
      if (in.take(16) != (n ^ 65535u) || n > size - pos || n > in.left)
        return false;
      while (n--) out[pos++] = in.take(8);
      continue;
    }
    if (!tables.init(in, type)) return false;
    for (;;) {
      unsigned sym = tables.literal.read(in);
      if (!in.valid || sym > 285) return false;
      if (sym == 256) break;
      if (sym < 256) {
        if (pos == size) return false;
        out[pos++] = sym;
        continue;
      }
      static constexpr uint16_t base[] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
        35,43,51,59,67,83,99,115,131,163,195,227,258};
      unsigned k = sym - 257;
      unsigned n = base[k] + in.take(k < 8 || k == 28 ? 0 : k / 4 - 1);
      unsigned d = tables.distance.read(in);
      if (!in.valid || d >= 30) return false;
      unsigned extra = d < 4 ? 0 : d / 2 - 1;
      unsigned back = d < 4 ? d + 1 : 1 + ((2 + (d & 1)) << extra) + in.take(extra);
      if (!in.valid || back > pos || n > size - pos) return false;
      while (n--) {
        out[pos] = out[pos - back];
        ++pos;
      }
    }
  } while (!last);
  return in.valid && !in.left && pos == size;
}
}  // namespace fontinflate
