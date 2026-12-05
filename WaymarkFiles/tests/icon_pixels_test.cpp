#include "../src/icon_pixels.hpp"
#include <cassert>
#include <vector>
#include <cstdio>

int main() {
    const unsigned sizes[]={8,16,18,20,24,27,32,36,48,64,128};
    for (unsigned size:sizes) {
        std::vector<unsigned int> folder(size*size+2,0x12345678u),file=folder;
        assert(RenderFileIcon(folder.data()+1,size,0));
        assert(RenderFileIcon(file.data()+1,size,1));
        assert(folder.front()==0x12345678u && folder.back()==0x12345678u);
        assert(file.front()==0x12345678u && file.back()==0x12345678u);
        unsigned opaque[2]={},transparent[2]={},different=0;
        for (unsigned i=1;i<=size*size;++i) {
            unsigned int pixels[]={folder[i],file[i]};
            for (unsigned k=0;k<2;++k) {
                unsigned alpha=pixels[k]>>24;
                assert(alpha==0 || alpha==255);
                if (!alpha) { assert(pixels[k]==0); ++transparent[k]; }
                else { ++opaque[k]; assert((pixels[k]&0x00ffffffu)!=0x00ff00ffu); }
            }
            if (folder[i]!=file[i]) ++different;
        }
        assert(opaque[0]>size && opaque[1]>size && transparent[0]>0 && transparent[1]>0 && different>size);
    }
    unsigned int guard=0x12345678u;
    assert(!RenderFileIcon(nullptr,16,0));
    assert(!RenderFileIcon(&guard,0,0));
    assert(!RenderFileIcon(&guard,129,0));
    assert(!RenderFileIcon(&guard,16,4));
    assert(guard==0x12345678u);
    std::puts("PASS: icon alpha, transparency, distinct shapes, bounds, and invalid sizes (11 resolutions)");
}
