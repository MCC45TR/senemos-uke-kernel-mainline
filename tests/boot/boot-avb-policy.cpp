// SPDX-License-Identifier: MIT
// Actual Qualcomm getter is injected unchanged by the COPR-only source runner.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>
#include "../../boot/image/boot-avb-policy.h"
using UINT32 = uint32_t;
using UINTN = size_t;
using CHAR8 = char;
using EFI_STATUS = unsigned;
constexpr unsigned EFI_SUCCESS = 0, EFI_INVALID_PARAMETER = 2;
#define CONST const
#define DEBUG(x) do {} while (false)
struct boot_img_hdr { UINT32 header_version, os_version; };
using boot_img_hdr_v3 = boot_img_hdr;
constexpr UINT32 BOOT_HEADER_VERSION_THREE = 3;
struct Props { std::map<std::string, std::string> values; };
struct AvbVBMetaData { const char* partition_name; const uint8_t* vbmeta_data; size_t vbmeta_size; };
struct AvbSlotVerifyData { size_t num_vbmeta_images; AvbVBMetaData* vbmeta_images; };
static int avb_strcmp(const char* a, const char* b) { return std::strcmp(a,b); }
static const char* avb_property_lookup(const uint8_t* data, size_t size,
                                      const char* key, size_t key_size, size_t* result_size) {
    assert(size == sizeof(Props) && key_size == 0);
    const auto& values = reinterpret_cast<const Props*>(data)->values;
    const auto found = values.find(key);
    if (found == values.end()) return nullptr;
    *result_size = found->second.size(); return found->second.data();
}
#include "qcom-boot-version-getter.inc"
static Props properties(UkeAvbProperty os, UkeAvbProperty patch) {
    Props p;
    if (os != UkeAvbProperty::Missing)
        p.values["com.android.build.boot.os_version"] = os == UkeAvbProperty::Valid ? "17" : "0";
    if (patch != UkeAvbProperty::Missing)
        p.values["com.android.build.boot.security_patch"] = patch == UkeAvbProperty::Valid ? "2026-01-01" : "2026-13-01";
    return p;
}
int main() {
    unsigned cases = 0;
    for (unsigned flags = 0; flags < 4; ++flags)
    for (bool chain : {false,true})
    for (bool compatibility : {false,true})
    for (auto os : {UkeAvbProperty::Missing,UkeAvbProperty::Valid,UkeAvbProperty::Invalid})
    for (auto patch : {UkeAvbProperty::Missing,UkeAvbProperty::Valid,UkeAvbProperty::Invalid}) {
        Props primary = properties(os,patch), boot;
        boot.values = {{"com.android.build.boot.os_version","14"},
                       {"com.android.build.boot.security_patch","2026-09-01"}};
        std::vector<AvbVBMetaData> images = {{"vbmeta",reinterpret_cast<const uint8_t*>(&primary),sizeof primary}};
        // Exact libavb source returns before traversing descriptors when bit2
        // is set. This fixture supplies the resulting getter input topology;
        // AOSP avbtool independently checks the real serialized properties.
        if (chain && !(flags & 2U))
            images.push_back({"boot",reinterpret_cast<const uint8_t*>(&boot),sizeof boot});
        AvbSlotVerifyData slots{images.size(),images.data()};
        boot_img_hdr header{4,compatibility ? 570425768U : 0U};
        UINT32 version = 0, security = 0;
        const auto actual = GetOsVerAndSecPactchLevel(&slots,&header,&version,&security);
        const auto selected = uke_boot_version_source({true,flags,os,patch,chain,true,compatibility});
        assert((actual == EFI_SUCCESS) == (selected != UkeBootVersionSource::Reject));
        if (selected == UkeBootVersionSource::BootVbmeta) {
            assert(version == ParseFooterOsVersion("14",2));
            assert(security == ParseFooterSecPatch("2026-09-01",10));
        } else if (selected == UkeBootVersionSource::PrimaryVbmeta) {
            assert(version == ParseFooterOsVersion("17",2));
            assert(security == ParseFooterSecPatch("2026-01-01",10));
        } else if (selected == UkeBootVersionSource::HeaderFallback) {
            assert(version == (570425768U >> 11));
            assert(security == (570425768U & 0x7ffU));
        }
        ++cases;
    }
    const auto valid = UkeAvbProperty::Valid;
    assert(uke_boot_version_source({false,3,valid,valid,false,true,true}) == UkeBootVersionSource::Reject);
    assert(uke_boot_version_source({true,4,valid,valid,false,true,true}) == UkeBootVersionSource::Reject);
    assert(uke_boot_version_source({true,0,valid,valid,true,false,true}) == UkeBootVersionSource::Reject);
    // Fitted A with valid primary props works at header0. Fitted B without
    // primary props cannot see a chained footer when verification is disabled.
    const auto missing = UkeAvbProperty::Missing;
    assert(uke_boot_version_source({true,3,valid,valid,true,true,false}) == UkeBootVersionSource::PrimaryVbmeta);
    assert(uke_boot_version_source({true,3,missing,missing,true,true,false}) == UkeBootVersionSource::Reject);
    assert(uke_boot_version_source({true,3,missing,missing,true,true,true}) == UkeBootVersionSource::HeaderFallback);
    std::cout << cases << " actual Qualcomm OS/SPL getter cases and fitted A/B/unknown-input policy controls passed\n";
}
