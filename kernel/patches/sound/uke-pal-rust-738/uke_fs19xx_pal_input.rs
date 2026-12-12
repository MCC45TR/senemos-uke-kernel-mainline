// SPDX-License-Identifier: GPL-2.0-only

//! On-demand, value-free input compatibility check for the Uke Q6APM mixer.

#[path = "uke_fs19xx_pal_fields.rs"]
mod fields;

/// Check the host layout without issuing a DSP command or retaining data.
///
/// # Safety
///
/// The C caller holds the provisioning mutex and supplies four aligned
/// native-endian position masks and four consecutive 24-byte records.
/// Both arrays must be live and immutable until the call returns.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uke_fs19xx_pal_input(positions: *const u32, records: *const u8) -> bool {
    // SAFETY: Both arrays are locked for the duration of this check.
    unsafe { fields::checked(positions, records) }.is_some()
}
