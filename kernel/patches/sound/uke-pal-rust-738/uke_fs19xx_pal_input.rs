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

/// Compare the four current coil estimates with two independent tuples.
/// Return only an aggregate category. A match cannot attest an earlier SET.
///
/// # Safety
///
/// The provisioning lock protects the same positions and records as the
/// format check plus the authenticated 5360-byte preset. The completed
/// coil reply contains four 24-byte records. All inputs are immutable and
/// valid until this synchronous call returns.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uke_fs19xx_pal_model(
    positions: *const u32,
    records: *const u8,
    tuning: *const u8,
    reply: *const u8,
) -> u32 {
    // SAFETY: The caller retains the provisioning lock across the reply.
    let Some([a, b, c, d]) = (unsafe { fields::checked(positions, records) }) else {
        return 0;
    };
    // SAFETY: The arrays have byte alignment and their sizes were checked
    // by the C caller and the GPR response parser.
    let preset = unsafe { &*tuning.cast::<[u8; 5360]>() };
    let sample = unsafe { &*reply.cast::<[u8; 96]>() };

    #[inline(always)]
    fn word(data: &[u8], offset: usize) -> u32 {
        u32::from_le_bytes([data[offset], data[offset + 1], data[offset + 2], data[offset + 3]])
    }

    // Class 7 uses four 588-byte lanes starting at offset 2744 in the
    // pinned tuning block. Each reference is the word at lane offset 244.
    const BASE: usize = 2744 + 244;
    const STRIDE: usize = 588;
    let r0 = word(sample, 0);
    let r1 = word(sample, 24);
    let r2 = word(sample, 48);
    let r3 = word(sample, 72);
    let staged = (r0 == u32::from_le_bytes(a.q12))
        & (r1 == u32::from_le_bytes(b.q12))
        & (r2 == u32::from_le_bytes(c.q12))
        & (r3 == u32::from_le_bytes(d.q12));
    let generic = (r0 == word(preset, BASE))
        & (r1 == word(preset, BASE + STRIDE))
        & (r2 == word(preset, BASE + 2 * STRIDE))
        & (r3 == word(preset, BASE + 3 * STRIDE));
    // ALSA order is unavailable, neither, staged only, preset only, both.
    1 + u32::from(staged) + 2 * u32::from(generic)
}
