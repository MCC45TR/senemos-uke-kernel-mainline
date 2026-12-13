/* SPDX-License-Identifier: MIT */
#ifndef UKE_BOOT_AVB_POLICY_H
#define UKE_BOOT_AVB_POLICY_H

/* Evaluate only independently validated inputs. This is a format prerequisite,
 * not signature verification or a claim that firmware will accept an image.
 * Qualcomm aef4e860: verification-disabled skips chained metadata; its later
 * OS/SPL getter then falls back to the primary VBMeta, followed by the header.
 * A zero header cannot supply that final fallback. Unknown layouts fail closed.
 */
enum class UkeBootVersionSource { Reject, PrimaryVbmeta, BootVbmeta, HeaderFallback };
enum class UkeAvbProperty { Missing, Valid, Invalid };
struct UkeBootAvbPolicy {
    bool primary_valid;
    unsigned flags;
    UkeAvbProperty primary_version;
    UkeAvbProperty primary_patch;
    bool direct_boot_chain;
    bool packaged_boot_metadata_valid;
    bool compatibility_header_valid;
};
static inline UkeBootVersionSource uke_boot_version_source(UkeBootAvbPolicy p)
{
    if (!p.primary_valid || (p.flags & ~3U))
        return UkeBootVersionSource::Reject;
    if (!(p.flags & 2U) && p.direct_boot_chain)
        return p.packaged_boot_metadata_valid ? UkeBootVersionSource::BootVbmeta
                                             : UkeBootVersionSource::Reject;
    if (p.primary_version == UkeAvbProperty::Invalid)
        return UkeBootVersionSource::Reject;
    if (p.primary_version == UkeAvbProperty::Missing)
        return p.compatibility_header_valid ? UkeBootVersionSource::HeaderFallback
                                            : UkeBootVersionSource::Reject;
    if (p.primary_patch == UkeAvbProperty::Invalid)
        return UkeBootVersionSource::Reject;
    if (p.primary_patch == UkeAvbProperty::Missing)
        return p.compatibility_header_valid ? UkeBootVersionSource::HeaderFallback
                                            : UkeBootVersionSource::Reject;
    return UkeBootVersionSource::PrimaryVbmeta;
}
#endif
