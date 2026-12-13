// SPDX-License-Identifier: MIT
#include "../../boot/image/boot-avb-core.hpp"
#include <cassert>
int main(int argc,char** argv) {
    using namespace uke_boot_avb;
    assert(argc==6);
    const auto raw=read(argv[1],capacity,capacity),canonical=read(argv[2],capacity,capacity),compat=read(argv[3],capacity,capacity);
    const auto m=metadata(argv[4]);
    assert(seal(raw,m)==canonical && seal(raw,m,true)==compat);
    assert(recognized(canonical) && recognized(compat) && !recognized(raw));
    const std::string directory=argv[5];
    const auto primary_a=read((directory+"/A.vbmeta").c_str(),256,1024*1024);
    const auto primary_b=read((directory+"/B.vbmeta").c_str(),256,1024*1024);
    const auto primary_c=read((directory+"/C.vbmeta").c_str(),256,1024*1024);
    assert(primary_policy(primary_a).primary_valid && primary_policy(primary_b).primary_valid);
    assert(primary_policy(primary_c).direct_boot_chain);
    assert(select_for_primary(canonical,primary_a)==canonical);
    assert(select_for_primary(canonical,primary_b)==compat);
    assert(select_for_primary(canonical,primary_c)==canonical);
    assert(select_for_primary(compat,primary_a)==canonical);
    for(const char* file: {"invalid-os.vbmeta","invalid-patch.vbmeta","duplicate.vbmeta"}) {
        const auto p=read((directory+"/"+file).c_str(),256,1024*1024);
        bool refused=false;
        try{(void)select_for_primary(canonical,p);}catch(const std::exception&){refused=true;}
        assert(refused);
    }
    Bytes changed=canonical;
    const std::string command="senemos.root=userdata msm.o82_vrr_test_min_hz=30";
    std::fill(changed.begin()+44,changed.begin()+1580,0);
    std::memcpy(changed.data()+44,command.data(),command.size());
    const auto refreshed=checked_header_change(canonical,changed,false);
    assert(recognized(refreshed));
    assert(std::equal(canonical.begin()+page,canonical.begin()+page+le32(canonical.data()+8),refreshed.begin()+page));
    assert(recognized(select_for_primary(refreshed,primary_b)));
    changed[page]^=1;
    bool refused=false;
    try{(void)checked_header_change(canonical,changed,false);}catch(const std::exception&){refused=true;}
    assert(refused);
    Bytes bad=canonical;
    const size_t end=page+aligned(le32(canonical.data()+8),page);
    const std::array<size_t,18> offsets{4,8,12,16,20,24,40,44,1584,page+56,
        end,end+4,end+20,end+104,end+112,end+256+168,capacity-64,capacity-1};
    for(const auto offset:offsets) {
        bad[offset]^=1;assert(!recognized(bad));bad[offset]^=1;
    }
    for(size_t offset: {size_t(4),size_t(12),size_t(96),size_t(104),size_t(120)}) {
        Bytes p=primary_a;p[offset]=255;assert(!primary_policy(p).primary_valid);
    }
    std::cout<<"A/B/C primary metadata selection, compact compatibility identity, checked VRR refresh, immutable Image and18 AVB mutation controls passed\n";
}
