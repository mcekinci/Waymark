#pragma once
#include <array>
#include <cstdint>
namespace environment_spike {
struct ImageProfile {std::uint32_t machine,timestamp,imageBytes,age;std::array<std::uint8_t,16> guid;};
inline constexpr ImageProfile image_x64{34404,1729457875,2539520,1,{23,212,61,220,220,69,49,168,29,115,119,217,91,250,178,139}};
inline constexpr ImageProfile image_x86{332,3516166664,1851392,1,{37,28,241,187,76,146,239,133,2,242,36,18,227,124,134,77}};
}
