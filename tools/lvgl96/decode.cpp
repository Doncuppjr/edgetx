#include <cstdlib>
#include <iostream>
#include <iterator>
#include <vector>
#include "font_inflate.h"

int main(int argc, char** argv)
{
  if (argc != 2) return 1;
  std::vector<uint8_t> src(std::istreambuf_iterator<char>(std::cin), {});
  std::vector<uint8_t> dst(std::strtoul(argv[1], nullptr, 10));
  if (!fontinflate::decode(src.data(), src.size(), dst.data(), dst.size()))
    return 2;
  std::cout.write(reinterpret_cast<const char*>(dst.data()), dst.size());
  return std::cout ? 0 : 3;
}
