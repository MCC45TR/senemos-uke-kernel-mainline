#ifndef UKE_BOOT_AVB_CORE_HPP
#define UKE_BOOT_AVB_CORE_HPP
// SPDX-License-Identifier: MIT
// Uke boot metadata formats. AVB layouts follow AOSP external/avb
// 5ac0c3a071d811846a62412383dd6e259f341e6e (MIT). Algorithm NONE is not an
// OEM signature. File helpers accept regular files only; slot reads belong to
// the existing native updater. This code never changes VBMeta or firmware.
#include <openssl/evp.h>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include <algorithm>
#include "boot-avb-policy.h"

namespace uke_boot_avb {
using Bytes = std::vector<uint8_t>;
constexpr size_t capacity = 100663296, page = 4096;
constexpr char stock_sha[] = "1eaf4858a7c70bee9b663b485f3192b164738bbdae3edbb986a5419621c8ef30";
inline size_t aligned(size_t n, size_t a) { return (n + a - 1) / a * a; }
struct File {
    int fd;
    explicit File(int value) : fd(value) {
        if (fd < 0) throw std::runtime_error(std::strerror(errno));
    }
    ~File() { close(fd); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
};
inline Bytes read(const char* name, size_t minimum, size_t maximum) {
    File input(open(name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat st{};
    if (fstat(input.fd, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 ||
        st.st_size < 0 || uint64_t(st.st_size) < minimum || uint64_t(st.st_size) > maximum)
        throw std::runtime_error("Input must be a bounded regular file with one link");
    Bytes bytes(static_cast<size_t>(st.st_size));
    for (size_t offset = 0; offset < bytes.size();) {
        const auto n = ::read(input.fd, bytes.data() + offset, bytes.size() - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) throw std::runtime_error("Truncated input");
        offset += static_cast<size_t>(n);
    }
    return bytes;
}
inline void write_new(const char* name, const Bytes& bytes) {
    File output(open(name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644));
    try {
        for (size_t offset = 0; offset < bytes.size();) {
            const auto n = ::write(output.fd, bytes.data() + offset, bytes.size() - offset);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) throw std::runtime_error("Output write failed");
            offset += static_cast<size_t>(n);
        }
        if (fsync(output.fd)) throw std::runtime_error("Output sync failed");
    } catch (...) { unlink(name); throw; }
}
inline uint32_t le32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
inline uint64_t le64(const uint8_t* p) { return le32(p) | uint64_t(le32(p + 4)) << 32; }
inline void be32(uint8_t* p, uint32_t n) {
    for (unsigned i = 0; i < 4; ++i) p[i] = uint8_t(n >> (24 - 8 * i));
}
inline void be64(uint8_t* p, uint64_t n) {
    for (unsigned i = 0; i < 8; ++i) p[i] = uint8_t(n >> (56 - 8 * i));
}
inline uint64_t decimal(const std::string& text) {
    uint64_t n = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), n);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size())
        throw std::runtime_error("Invalid unsigned metadata number");
    return n;
}
inline void version(const std::string& text) {
    unsigned fields = 0;
    uint64_t result = 0;
    size_t start = 0;
    do {
        const size_t end = text.find('.', start);
        const auto part = text.substr(start, end == std::string::npos ? end : end - start);
        const uint64_t n = decimal(part);
        if (n > 127 || ++fields > 3) throw std::runtime_error("Invalid Android version");
        result |= n;
        if (end == std::string::npos) break;
        start = end + 1;
    } while (true);
    if (!result) throw std::runtime_error("Zero Android property version");
}
inline void security_patch(const std::string& text) {
    if (text.size() != 10 || text[4] != '-' || text[7] != '-')
        throw std::runtime_error("Invalid security patch date");
    const auto year = decimal(text.substr(0, 4));
    const auto month = decimal(text.substr(5, 2));
    const auto day = decimal(text.substr(8, 2));
    static constexpr unsigned days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (year < 2000 || year > 2127 || !month || month > 12 || !day)
        throw std::runtime_error("Invalid security patch date");
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    if (day > days[month - 1] + (month == 2 && leap))
        throw std::runtime_error("Invalid security patch day");
}
struct Metadata {
    std::string os, patch, fingerprint;
    uint64_t rollback;
    uint32_t compatibility_header;
    std::array<uint8_t, 32> salt;
};
inline Metadata metadata(const char* name) {
    const auto bytes = read(name, 1, 4096);
    const std::string text(bytes.begin(), bytes.end());
    if (text.back() != '\n') throw std::runtime_error("Metadata needs a final newline");
    std::map<std::string, std::string> fields;
    size_t start = 0;
    while (start < text.size()) {
        const size_t end = text.find('\n', start);
        const auto line = text.substr(start, end - start);
        const size_t split = line.find('=');
        if (split == std::string::npos || split == 0 || split + 1 == line.size())
            throw std::runtime_error("Malformed metadata field");
        for (const unsigned char c : line)
            if (c < 32 || c > 126) throw std::runtime_error("Non-ASCII metadata");
        if (!fields.emplace(line.substr(0, split), line.substr(split + 1)).second)
            throw std::runtime_error("Repeated metadata field");
        start = end + 1;
    }
    if (fields.size() != 8 || fields.at("schema") != "1" ||
        fields.at("profile") != "OS3.0.304.0.WOZMIXM" ||
        fields.at("stock_boot_sha256") != stock_sha)
        throw std::runtime_error("Unreviewed firmware compatibility profile");
    Metadata m{fields.at("os_version"), fields.at("security_patch"),
               fields.at("fingerprint"), decimal(fields.at("rollback_index")), 570425768, {}};
    if (decimal(fields.at("compat_header_os_version")) != m.compatibility_header)
        throw std::runtime_error("Unknown legacy header compatibility baseline");
    version(m.os); security_patch(m.patch);
    if (m.fingerprint.size() > 256 || m.fingerprint.find("Xiaomi/uke_global/uke:") != 0)
        throw std::runtime_error("Foreign or oversized boot fingerprint");
    if (m.os != "14" || m.patch != "2026-09-01" || m.rollback != 1788220800 ||
        m.fingerprint != "Xiaomi/uke_global/uke:14/UKQ1.240624.001/OS3.0.304.0.WOZMIXM:user/release-keys")
        throw std::runtime_error("Metadata differs from the reviewed stock template");
    const auto hex = [](char c) -> unsigned { return c <= '9' ? unsigned(c - '0') : unsigned(c - 'a' + 10); };
    for (size_t i = 0; i < m.salt.size(); ++i)
        m.salt[i] = uint8_t(hex(stock_sha[2*i]) * 16 + hex(stock_sha[2*i+1]));
    return m;
}
inline size_t input_size(const Bytes& image) {
    if (image.size() != capacity || std::memcmp(image.data(), "ANDROID!", 8) ||
        le32(image.data()+40) != 4 || le32(image.data()+20) != 1584 ||
        le32(image.data()+12) || le32(image.data()+16) || le32(image.data()+1580) ||
        !std::memchr(image.data()+44, 0, 1536))
        throw std::runtime_error("Expected zero-version, kernel-only Uke boot v4 image");
    for (size_t i = 24; i < 40; ++i)
        if (image[i]) throw std::runtime_error("Reserved header field set");
    for (size_t i = 1584; i < page; ++i)
        if (image[i]) throw std::runtime_error("Nonzero header padding");
    const size_t kernel = le32(image.data()+8);
    if (kernel < 64 || kernel > capacity - page ||
        le32(image.data()+page+56) != 0x644d5241 ||
        le64(image.data()+page+16) < kernel || le64(image.data()+page+16) > 512*1024*1024 ||
        (le64(image.data()+page+24) & 1))
        throw std::runtime_error("Invalid raw ARM64 kernel payload");
    const size_t size = page + aligned(kernel, page);
    if (size > capacity - 2*page) throw std::runtime_error("No AVB metadata capacity");
    for (size_t i = page + kernel; i < capacity; ++i)
        if (image[i]) throw std::runtime_error("Nonzero padding or pre-existing metadata");
    return size;
}
inline std::array<uint8_t, 32> digest(const Metadata& m, const Bytes& image, size_t size) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    std::array<uint8_t, 32> result{}; unsigned bytes = 0;
    if (!ctx || EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(ctx.get(), m.salt.data(), m.salt.size()) != 1 ||
        EVP_DigestUpdate(ctx.get(), image.data(), size) != 1 ||
        EVP_DigestFinal_ex(ctx.get(), result.data(), &bytes) != 1 || bytes != result.size())
        throw std::runtime_error("SHA256 computation failed");
    return result;
}
inline void property(Bytes& descriptors, const std::string& key, const std::string& value) {
    const size_t offset = descriptors.size(), bytes = aligned(32 + key.size()+1 + value.size()+1, 8);
    descriptors.resize(offset + bytes, 0);
    auto* p = descriptors.data()+offset;
    be64(p, 0); be64(p+8, bytes-16); be64(p+16, key.size()); be64(p+24, value.size());
    std::memcpy(p+32, key.c_str(), key.size()+1);
    std::memcpy(p+33+key.size(), value.c_str(), value.size()+1);
}
inline Bytes seal(Bytes image, const Metadata& m, bool compatibility = false) {
    const size_t size = input_size(image);
    if (compatibility)
        for (unsigned i = 0; i < 4; ++i)
            image[16+i] = uint8_t(m.compatibility_header >> (8*i));
    const auto hash = digest(m, image, size);
    Bytes descriptors(200, 0);
    auto* p = descriptors.data();
    be64(p, 2); be64(p+8, 184); be64(p+16, size);
    std::memcpy(p+24, "sha256", 6);
    be32(p+56, 4); be32(p+60, 32); be32(p+64, 32);
    std::memcpy(p+132, "boot", 4);
    std::memcpy(p+136, m.salt.data(), 32); std::memcpy(p+168, hash.data(), 32);
    property(descriptors, "com.android.build.boot.os_version", m.os);
    property(descriptors, "com.android.build.boot.security_patch", m.patch);
    property(descriptors, "com.android.build.boot.fingerprint", m.fingerprint);
    const size_t vbmeta_size = 256 + aligned(descriptors.size(), 64);
    if (size + aligned(vbmeta_size, page) + page > capacity)
        throw std::runtime_error("AVB metadata exceeds boot capacity");
    p = image.data()+size;
    std::memcpy(p, "AVB0", 4); be32(p+4, 1); be32(p+8, 0);
    be64(p+20, aligned(descriptors.size(), 64));
    be64(p+104, descriptors.size()); be64(p+112, m.rollback);
    std::memcpy(p+128, "Uke boot metadata 1", 19);
    std::memcpy(p+256, descriptors.data(), descriptors.size());
    p = image.data()+capacity-64;
    std::memcpy(p, "AVBf", 4); be32(p+4, 1); be32(p+8, 0);
    be64(p+12, size); be64(p+20, size); be64(p+28, vbmeta_size);
    return image;
}
inline std::string hex(const uint8_t* bytes, size_t size) {
    static constexpr char alphabet[] = "0123456789abcdef";
    std::string text;
    for (size_t i = 0; i < size; ++i) {
        text += alphabet[bytes[i] >> 4]; text += alphabet[bytes[i] & 15];
    }
    return text;
}
inline std::string image_hash(const Bytes& image) {
    std::array<uint8_t, 32> hash{}; unsigned size = 0;
    if (EVP_Digest(image.data(), image.size(), hash.data(), &size, EVP_sha256(), nullptr) != 1 || size != hash.size())
        throw std::runtime_error("Image SHA256 computation failed");
    return hex(hash.data(), hash.size());
}
inline void formats(Bytes raw, const Metadata& m) {
    const size_t hash_offset = input_size(raw) + 256 + 168;
    const auto canonical = seal(raw, m);
    const auto compatibility = seal(std::move(raw), m, true);
    for (size_t i = 0; i < capacity; ++i)
        if (canonical[i] != compatibility[i] && !(i >= 16 && i < 20) &&
            !(i >= hash_offset && i < hash_offset+32))
            throw std::runtime_error("Compatibility format changes unexpected bytes");
    std::cout << "{\"schema_version\":1,\"canonical_sha256\":\"" << image_hash(canonical)
              << "\",\"canonical_os_version\":0,\"compatibility\":{\"name\":\"legacy-header-fallback-v1\",\"os_version\":"
              << m.compatibility_header << ",\"sha256\":\"" << image_hash(compatibility)
              << "\",\"patches\":[{\"offset\":16,\"before\":\"" << hex(canonical.data()+16,4)
              << "\",\"after\":\"" << hex(compatibility.data()+16,4)
              << "\"},{\"offset\":" << hash_offset << ",\"before\":\"" << hex(canonical.data()+hash_offset,32)
              << "\",\"after\":\"" << hex(compatibility.data()+hash_offset,32)
              << "\"}]},\"physical_acceptance\":false}\n";
}
inline Metadata reviewed_metadata() {
    Metadata m{"14","2026-09-01",
        "Xiaomi/uke_global/uke:14/UKQ1.240624.001/OS3.0.304.0.WOZMIXM:user/release-keys",
        1788220800,570425768,{}};
    const auto nibble=[](char c)->unsigned{return c<='9'?unsigned(c-'0'):unsigned(c-'a'+10);};
    for(size_t i=0;i<32;++i)m.salt[i]=uint8_t(nibble(stock_sha[2*i])*16+nibble(stock_sha[2*i+1]));
    return m;
}
inline bool has_footer(const Bytes& image) {
    return image.size()==capacity && !std::memcmp(image.data()+capacity-64,"AVBf",4);
}
inline Bytes unsealed(const Bytes& image) {
    if(image.size()!=capacity)throw std::runtime_error("Wrong AVB boot capacity");
    const size_t kernel=le32(image.data()+8);
    if(kernel<64 || kernel>capacity-3*page)throw std::runtime_error("Wrong AVB kernel size");
    Bytes raw=image;
    std::fill(raw.begin()+page+aligned(kernel,page),raw.end(),0);
    std::fill(raw.begin()+16,raw.begin()+20,0);
    return raw;
}
inline bool recognized(const Bytes& image) {
    try {
        if(!has_footer(image))return false;
        const auto os=le32(image.data()+16);
        if(os!=0 && os!=reviewed_metadata().compatibility_header)return false;
        return seal(unsealed(image),reviewed_metadata(),os!=0)==image;
    } catch(const std::exception&) {return false;}
}
inline Bytes checked_header_change(const Bytes& original,const Bytes& changed,bool compatibility) {
    if(!recognized(original) || original.size()!=changed.size())
        throw std::runtime_error("Original boot metadata is not admitted");
    for(size_t i=0;i<original.size();++i)
        if(original[i]!=changed[i] && !(i>=16 && i<20) && !(i>=44 && i<1580))
            throw std::runtime_error("Boot transformation changed more than header controls");
    return seal(unsealed(changed),reviewed_metadata(),compatibility);
}
inline uint32_t read_be32(const Bytes& b,size_t p) {
    if(p>b.size() || b.size()-p<4)throw std::runtime_error("VBMeta word bounds");
    return uint32_t(b[p])<<24 | uint32_t(b[p+1])<<16 | uint32_t(b[p+2])<<8 | b[p+3];
}
inline uint64_t read_be64(const Bytes& b,size_t p) {
    return uint64_t(read_be32(b,p))<<32 | read_be32(b,p+4);
}
inline UkeBootAvbPolicy primary_policy(const Bytes& b) {
    UkeBootAvbPolicy result{false,0,UkeAvbProperty::Missing,UkeAvbProperty::Missing,false,false,false};
    try {
        if(b.size()<256 || b.size()>1024*1024 || std::memcmp(b.data(),"AVB0",4) ||
            read_be32(b,4)!=1 || read_be32(b,8)>3 || read_be32(b,28)>6)
            throw std::runtime_error("Unknown primary VBMeta layout");
        const auto auth=read_be64(b,12),aux=read_be64(b,20),offset=read_be64(b,96),bytes=read_be64(b,104);
        if(auth>1024*1024 || aux>1024*1024 || auth%64 || aux%64 ||
            256+auth+aux>b.size() || offset>aux || bytes>aux-offset)
            throw std::runtime_error("Primary VBMeta section bounds");
        result.flags=read_be32(b,120);
        if(result.flags&~3U)throw std::runtime_error("Unknown primary VBMeta flags");
        const size_t end=size_t(256+auth+offset+bytes);
        bool os_seen=false,patch_seen=false,chain_seen=false;
        for(size_t p=size_t(256+auth+offset);p<end;) {
            if(end-p<16)throw std::runtime_error("Truncated primary descriptor");
            const auto tag=read_be64(b,p),following=read_be64(b,p+8);
            if(following>uint64_t(end-p-16) || following%8)
                throw std::runtime_error("Primary descriptor bounds");
            const size_t total=16+size_t(following);
            if(tag==0) {
                if(total<32)throw std::runtime_error("Truncated property");
                const auto key=read_be64(b,p+16),value=read_be64(b,p+24);
                if(key>1024 || value>1024 || key+value+34>total ||
                    b[p+32+key] || b[p+33+key+value])throw std::runtime_error("Property bounds/termination");
                const std::string name(b.begin()+p+32,b.begin()+p+32+size_t(key));
                const std::string text(b.begin()+p+33+size_t(key),b.begin()+p+33+size_t(key+value));
                const auto printable=[](unsigned char c){return c>=32 && c<=126;};
                if(name.empty() || !std::all_of(name.begin(),name.end(),printable) ||
                    !std::all_of(text.begin(),text.end(),printable))
                    throw std::runtime_error("Invalid primary property text");
                if(name=="com.android.build.boot.os_version") {
                    if(os_seen)throw std::runtime_error("Duplicate primary OS property");
                    os_seen=true;result.primary_version=UkeAvbProperty::Invalid;
                    try{version(text);result.primary_version=UkeAvbProperty::Valid;}catch(const std::exception&){}
                } else if(name=="com.android.build.boot.security_patch") {
                    if(patch_seen)throw std::runtime_error("Duplicate primary patch property");
                    patch_seen=true;result.primary_patch=UkeAvbProperty::Invalid;
                    try{security_patch(text);result.primary_patch=UkeAvbProperty::Valid;}catch(const std::exception&){}
                }
            } else if(tag==4) {
                if(total<92)throw std::runtime_error("Truncated chained partition");
                const auto name_bytes=read_be32(b,p+20),key_bytes=read_be32(b,p+24);
                if(name_bytes>1024 || key_bytes>16384 || uint64_t(name_bytes)+key_bytes+92>total)
                    throw std::runtime_error("Chained partition bounds");
                const std::string name(b.begin()+p+92,b.begin()+p+92+name_bytes);
                if(name.empty() || !std::all_of(name.begin(),name.end(),[](unsigned char c){
                    return (c>='a' && c<='z') || (c>='A' && c<='Z') ||
                           (c>='0' && c<='9') || c=='_' || c=='-';}))
                    throw std::runtime_error("Invalid chained partition name");
                if(name=="boot") {
                    if(chain_seen)throw std::runtime_error("Duplicate boot chain");
                    chain_seen=true;result.direct_boot_chain=true;
                }
            }
            p+=total;
        }
        result.primary_valid=true;
    } catch(const std::exception&) {result.primary_valid=false;}
    return result;
}
inline Bytes select_for_primary(const Bytes& image,const Bytes& primary) {
    if(!recognized(image))throw std::runtime_error("Unverified packaged boot metadata");
    auto policy=primary_policy(primary);
    policy.packaged_boot_metadata_valid=true;
    const auto preferred=uke_boot_version_source(policy);
    if(preferred==UkeBootVersionSource::PrimaryVbmeta || preferred==UkeBootVersionSource::BootVbmeta)
        return checked_header_change(image,image,false);
    policy.compatibility_header_valid=true;
    if(uke_boot_version_source(policy)!=UkeBootVersionSource::HeaderFallback)
        throw std::runtime_error("Target slot cannot obtain valid OS/SPL metadata");
    return checked_header_change(image,image,true);
}
}
#endif
