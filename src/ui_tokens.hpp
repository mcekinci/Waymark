#pragma once
// Shared light button states in RGB order; each Win32 adapter supplies system high-contrast pairs.
namespace waymark_colors {
inline constexpr unsigned danger=0xb02828,dangerHot=0x921e1e,dangerDown=0x7a1818,dangerOff=0xdca8a8;
inline constexpr unsigned accentHot=0x0f4572,accentDown=0x0c3a61,accentOff=0x9cb2c6;
inline constexpr unsigned buttonHot=0xebf1f7,buttonDown=0xdee6ee,buttonEdgeHot=0x8c9eaf,buttonEdge=0xbec8d2,buttonOff=0xdde2e7,textOff=0x929da8;
inline constexpr unsigned ref(unsigned rgb){return ((rgb&0xff)<<16)|(rgb&0xff00)|((rgb>>16)&0xff);}
}
