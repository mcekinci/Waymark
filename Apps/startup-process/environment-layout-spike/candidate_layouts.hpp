#pragma once
#include <cstdint>
namespace environment_spike {
// Exact DIA evidence in layout-profile-candidates.json; runtime proof is separate.
struct Layout {std::uint32_t pointerBytes,pebSize,pebParameters,parametersBytes,maximumLength,length,flags,cwd,environment,environmentBytes,image,command,unicodeBytes,unicodeLength,unicodeMaximum,unicodeBuffer;};
inline constexpr Layout x64{8,2008,32,1104,0,4,8,56,128,1008,96,112,16,0,2,8};
inline constexpr Layout x86{4,1168,16,712,0,4,8,36,72,656,56,64,8,0,2,4};
}
