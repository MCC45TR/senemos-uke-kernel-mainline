/* Copyright (c) 2017-2021, The Linux Foundation. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 * * Redistributions of source code must retain the above copyright
 *  notice, this list of conditions and the following disclaimer.
 *  * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following
 * disclaimer in the documentation and/or other materials provided
 *  with the distribution.
 *   * Neither the name of The Linux Foundation nor the names of its
 * contributors may be used to endorse or promote products derived
 * from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED "AS IS" AND ANY EXPRESS OR IMPLIED
 * WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR
 * BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE
 * OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN
 * IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Changes from Qualcomm Innovation Center, Inc. are provided
 * under the following license:
 * Copyright (c) 2022-2025 Qualcomm Innovation Center, Inc. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause-Clear
 */

static UINT32 ParseFooterOsVersion (CONST CHAR8 *Ptr, UINTN Size)
{
  UINT32 Major = 0;
  UINT32 Minor = 0;
  UINT32 SubMinor = 0;
  UINT32 Separator = 0;
  UINTN Index = 0;

  while (Index < Size) {
    if (Ptr[Index] == '.') {
      Separator++;
    }
    else if (Separator == 0) {
      Major *= 10;
      Major += Ptr[Index] - '0';
    }
    else if (Separator == 1) {
      Minor *= 10;
      Minor += Ptr[Index] - '0';
    }
    else if (Separator == 2) {
      SubMinor *= 10;
      SubMinor += Ptr[Index] - '0';
    }
    else {
      return 0;
    }

    Index++;
  }

  return ((Major << 14) | (Minor << 7) | SubMinor);
}


static UINT32 ParseFooterSecPatch (CONST CHAR8 *Ptr, UINTN Size)
{
  UINT32 Year = 0;
  UINT32 Month = 0;
  UINT32 Day = 0;
  UINT32 Separator = 0;
  UINTN Index = 0;

  while (Index < Size) {
    if (Ptr[Index] == '-') {
      Separator++;
    }
    else if (Separator == 0) {
      Year *= 10;
      Year += Ptr[Index] - '0';
    }
    else if (Separator == 1) {
      Month *= 10;
      Month += Ptr[Index] - '0';
    }
    else if (Separator == 2) {
      Day *= 10;
      Day += Ptr[Index] - '0';
    }
    else {
      return 0;
    }

    Index++;
  }

  if (Year == 0 ||
    Year < 2000 ||
    Month == 0 ||
    Month > 12 ||
    Day == 0 ||
    Day > 31) {
    return 0;
  }

  return ((Day << 11) | ((Year - 2000) << 4) | Month);
}


static EFI_STATUS GetOsVerAndSecPactchLevel (AvbSlotVerifyData *SlotData,
                                             boot_img_hdr *BootImgHdr,
                                             UINT32 *OsVersion,
                                             UINT32 *SecPatch)
{
  CONST CHAR8 *PropValPtr  = NULL;
  UINTN PropValSize = 0;
  UINT32 OsVersionRaw;
  size_t Index;

  /* Check if boot image is chained parttion.
   */

  for (Index = 1; Index < SlotData->num_vbmeta_images; Index++) {
    if (avb_strcmp (SlotData->vbmeta_images[Index].partition_name, "boot")
        == 0 ) {
        break;
      }
  }

  if (Index >= SlotData->num_vbmeta_images) {
    /* Extract os_version and security_patch from vbmeta instead */
    Index = 0;
  }

  PropValPtr = avb_property_lookup (SlotData->vbmeta_images[Index].vbmeta_data,
                                    SlotData->vbmeta_images[Index].vbmeta_size,
                                    "com.android.build.boot.os_version",
                                    0,
                                    &PropValSize);
  if (PropValPtr != NULL) {
    *OsVersion = ParseFooterOsVersion (PropValPtr, PropValSize);
    if (*OsVersion == 0) {
      DEBUG ((EFI_D_ERROR, "Footer os_version format invalid\n"));
      return EFI_INVALID_PARAMETER;
    }
  }
  else {
    DEBUG ((EFI_D_ERROR, "Footer osP_version prop not found \n"));
    goto Try_Header;
  }

  PropValPtr = NULL;
  PropValPtr = avb_property_lookup (SlotData->vbmeta_images[Index].vbmeta_data,
                                    SlotData->vbmeta_images[Index].vbmeta_size,
                                    "com.android.build.boot.security_patch",
                                    0,
                                    &PropValSize);
  if (PropValPtr != NULL) {
    *SecPatch = ParseFooterSecPatch (PropValPtr, PropValSize);
    if (*SecPatch == 0) {
      DEBUG ((EFI_D_ERROR, "Footer security_patch format invalid\n"));
      return EFI_INVALID_PARAMETER;
    }
  }
  else {
    DEBUG ((EFI_D_ERROR, "Footer SecPatch prop not found \n"));
    goto Try_Header;
  }

  DEBUG ((EFI_D_INFO, "Ftr OsVer:0x%x SPL:0x%x\n", *OsVersion, *SecPatch));
  return EFI_SUCCESS;

Try_Header:

  if (BootImgHdr->header_version >= BOOT_HEADER_VERSION_THREE) {
    OsVersionRaw = ((boot_img_hdr_v3 *)BootImgHdr)->os_version;
  }
  else {
    OsVersionRaw = ((boot_img_hdr *)BootImgHdr)->os_version;
  }

  if (OsVersionRaw == 0) {
    DEBUG ((EFI_D_ERROR, "Boot image header OS version == 0 \n"));
    return EFI_INVALID_PARAMETER;
  }

  *OsVersion = (OsVersionRaw >> 11) & 0x1FFFFF;
  if (*OsVersion == 0) {
    DEBUG ((EFI_D_ERROR, "Header Os Version format invalid\n"));
    return EFI_INVALID_PARAMETER;
  }

  *SecPatch = OsVersionRaw & 0x7FF;
  if (*SecPatch == 0) {
    DEBUG ((EFI_D_ERROR, "Header security patch format invalid\n"));
    return EFI_INVALID_PARAMETER;
  }

  DEBUG ((EFI_D_INFO, "Hdr OsVer:0x%x SPL:0x%x\n", *OsVersion, *SecPatch));
  return EFI_SUCCESS;
}
