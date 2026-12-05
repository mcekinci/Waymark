#include "../src/progress_math.hpp"
#include <cassert>
#include <cstdio>
#include <cmath>
// Exact independent oracle without a compiler-specific 128-bit integer.
static unsigned ExactPixels(uint64_t value,uint64_t maximum,unsigned width){
    unsigned low=0,high=width;uint64_t quotient=maximum/width,remainder=maximum%width;
    while(low<high){unsigned middle=(low+high+1)/2;uint64_t threshold=quotient*middle+(remainder*middle+width-1)/width;if(value>=threshold)low=middle;else high=middle-1;}return low;
}
int main() {
    assert(RatioPixels(0,0,100)==0 && RatioPixels(1,1,100)==100);
    uint64_t random=17;
    for (unsigned i=0;i<100000;++i) {
        random=random*6364136223846793005ull+1; uint64_t maximum=random ? random : 1;
        random=random*6364136223846793005ull+1; uint64_t value=random%maximum;
        unsigned width=i%4096+1;
        auto expected=ExactPixels(value,maximum,width);
        unsigned actual=RatioPixels(value,maximum,width);
        assert(actual<=expected && expected-actual<=1);
    }
    unsigned previous=0;
    for (uint64_t value=0;value<=100000;++value) {
        unsigned pixels=SizeBarPixels(value,100000,4096,true);
        unsigned reference=static_cast<unsigned>(std::log1p(static_cast<double>(value))/std::log1p(100000.)*4096.);
        assert(pixels>=previous && pixels<=4096 && (pixels>reference ? pixels-reference : reference-pixels)<=1);
        previous=pixels;
    }
    assert(SizeBarPixels(0,UINT64_MAX,100,true)==0 && SizeBarPixels(UINT64_MAX,UINT64_MAX,100,true)==100);
    assert(SizeBarPixels(1024,UINT64_MAX,100,true)>SizeBarPixels(1024,UINT64_MAX,100,false));
    assert(RatioPixels(UINT64_MAX-1,UINT64_MAX,100)<=100);
    uint64_t total=UINT64_MAX-3; assert(!AddSize(total,4) && total==UINT64_MAX-3);
    assert(AddSize(total,3) && total==UINT64_MAX);
    assert(SaturatingSizeAdd(UINT64_MAX,1)==UINT64_MAX && SaturatingSizeAdd(10,20)==30);
    std::puts("PASS: 100000 64-bit ratio cases, pixel error bounds, overflow-safe accumulation, logarithmic monotonicity/reference/limits");
}
