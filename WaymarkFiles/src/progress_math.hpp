#pragma once
#include <stdint.h>

// A fixed-point ratio avoids overflow even for values near UINT64_MAX.
inline unsigned RatioPixels(uint64_t value,uint64_t maximum,unsigned width) {
    if (!maximum || !value || !width) return 0;
    if (value>=maximum) return width;
    uint64_t remainder=value;
    unsigned fraction=0;
    for (unsigned bit=0;bit<16;++bit) {
        fraction<<=1;
        if (remainder>=maximum-remainder) { remainder-=maximum-remainder; fraction|=1; }
        else remainder+=remainder;
    }
    return static_cast<unsigned>((static_cast<uint64_t>(fraction)*width)/65536);
}
inline bool AddSize(uint64_t& total,uint64_t value) {
    if (UINT64_MAX-total<value) return false;
    total+=value; return true;
}
inline uint64_t SaturatingSizeAdd(uint64_t a,uint64_t b) { return UINT64_MAX-a<b ? UINT64_MAX : a+b; }

// log2(value+1), evaluated without a downloaded math runtime. The fractional
// binary logarithm is refined by squaring a normalized [1,2) significand.
inline uint64_t LogSize(uint64_t value) {
    if (!value) return 0;
    double x=static_cast<double>(value)+1.; uint64_t whole=0,fraction=0;
    while (x>=2.) { x*=.5; ++whole; }
    for (unsigned i=0;i<16;++i) { fraction<<=1; x*=x; if (x>=2.) { x*=.5; fraction|=1; } }
    return (whole<<16)|fraction;
}
inline unsigned SizeBarPixels(uint64_t value,uint64_t maximum,unsigned width,bool logarithmic) {
    return logarithmic ? RatioPixels(LogSize(value),LogSize(maximum),width) : RatioPixels(value,maximum,width);
}
