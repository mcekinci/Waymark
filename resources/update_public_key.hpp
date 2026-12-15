#pragma once
// make-key creates the public include once. Source-only builds can still review releases.
#if __has_include("update_public_key.inc")
#include "update_public_key.inc"
#else
inline constexpr unsigned char waymarkUpdateKey[]={0};
#endif
