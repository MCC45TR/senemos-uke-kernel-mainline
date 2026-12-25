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
/// Return two aggregate categories. A match cannot attest an earlier SET.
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
        u32::from_le_bytes([
            data[offset],
            data[offset + 1],
            data[offset + 2],
            data[offset + 3],
        ])
    }

    // Class 7 uses four 588-byte lanes starting at offset 2744 in the
    // pinned tuning block. Each reference is the word at lane offset 244.
    const BASE: usize = 2744 + 244;
    const STRIDE: usize = 588;
    // The low byte reports equality. The high byte compares temperatures
    // computed with the two possible reference sets. Each byte carries
    // one valid bit and two agreement bits until all lanes are checked.
    #[inline(always)]
    fn lane(sample: &[u8], preset: &[u8], i: usize, host: u32) -> u32 {
        let r = word(sample, i * 24);
        let measured = word(sample, i * 24 + 4) as i32;
        let reference = word(preset, BASE + i * STRIDE);
        let coefficient = word(preset, BASE + i * STRIDE - 12);
        let direct = 1 | (u32::from(r == host) << 1) | (u32::from(r == reference) << 2);

        // The fitted signed calculation shifts R by 12. Stay within its
        // positive input and non-wrapping product domain for both ratios.
        // Only the authenticated profile with coefficient 257 is supported.
        if coefficient != 257
            || !(1..=0x7ffff).contains(&r)
            || !(0x2000..=0x32000).contains(&reference)
        {
            return direct;
        }
        let Some(x) = (r << 12).checked_div(host) else {
            return direct;
        };
        let y = (r << 12) / reference;
        if x >= 32768 || y >= 32768 {
            return direct;
        }
        // 65535 = 257 * 255. Evaluate the integer quotient before
        // subtracting the unity ratio, including below the baseline.
        let fits = |q: u32| measured == 102400 + 255 * (q as i32 - 4096);
        direct | (1 << 8) | (u32::from(fits(x)) << 9) | (u32::from(fits(y)) << 10)
    }

    let flags = lane(sample, preset, 0, u32::from_le_bytes(a.q12))
        & lane(sample, preset, 1, u32::from_le_bytes(b.q12))
        & lane(sample, preset, 2, u32::from_le_bytes(c.q12))
        & lane(sample, preset, 3, u32::from_le_bytes(d.q12));
    // ALSA order is unavailable, neither, staged only, preset only, both.
    (flags & 0x101) + ((flags & 0x606) >> 1)
}

/// Compare the four class 7 reference words in a fixed GET_CFG response.
/// Return one whole-tuple category. Zero denotes an unusable observation.
/// This is independent of the changing coil estimates and never admits gain.
///
/// # Safety
///
/// The caller holds the same provisioning lock and immutable inputs as
/// uke_fs19xx_pal_model. The final pointer borrows exactly 36 accessible
/// reply bytes after validation of the response envelope and parameter.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uke_fs19xx_pal_r25(
    positions: *const u32,
    records: *const u8,
    tuning: *const u8,
    reply: *const u8,
) -> u32 {
    // SAFETY: All borrows end before the callback releases the received packet.
    let Some([a, b, c, d]) = (unsafe { fields::checked(positions, records) }) else {
        return 0;
    };
    // SAFETY: The caller checks both sizes. These arrays have byte alignment.
    let preset = unsafe { &*tuning.cast::<[u8; 5360]>() };
    let data = unsafe { &*reply.cast::<[u8; 36]>() };
    // GET writes the count and four words. Never interpret unspecified
    // version, trim or alignment bytes as acknowledgment of calibration.
    if data[2..4] != [4, 0] || !fields::initial_model(preset) {
        return 0;
    }
    #[inline(always)]
    fn lane(data: &[u8; 36], preset: &[u8; 5360], i: usize, host: &fields::Record) -> u32 {
        let pos = 8 + 8 * i;
        let seed = 2744 + 244 + 588 * i;
        let current = [data[pos], data[pos + 1], data[pos + 2], data[pos + 3]];
        if !(0x2000..=0x32000).contains(&u32::from_le_bytes(current)) {
            return 0;
        }
        1 | (u32::from(current == host.q12) << 1)
            | (u32::from(current == preset[seed..seed + 4]) << 2)
    }
    let all = lane(data, preset, 0, a)
        & lane(data, preset, 1, b)
        & lane(data, preset, 2, c)
        & lane(data, preset, 3, d);
    // ALSA order: unavailable, neither, staged only, preset only, both.
    (all & 1) + (all >> 1)
}

/// Classify how much a four-word reply can distinguish. The result
/// neither identifies physical channels nor authorizes a DSP write.
///
/// # Safety
///
/// The caller holds the provisioning mutex over the same masks, records
/// and authenticated 5360-byte preset as uke_fs19xx_pal_r25.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uke_fs19xx_pal_separation(
    positions: *const u32,
    records: *const u8,
    tuning: *const u8,
) -> u32 {
    // SAFETY: All three inputs are borrowed under the provisioning lock.
    let Some([a, b, c, d]) = (unsafe { fields::checked(positions, records) }) else {
        return 0;
    };
    // SAFETY: The locked preset is fixed-size and byte-aligned.
    let p = unsafe { &*tuning.cast::<[u8; 5360]>() };
    if !fields::initial_model(p) {
        return 0;
    }
    let overlaps = (a.q12 == p[2988..2992])
        | (b.q12 == p[3576..3580])
        | (c.q12 == p[4164..4168])
        | (d.q12 == p[4752..4756]);
    let repeated = (a.q12 == b.q12) | (a.q12 == c.q12) | (a.q12 == d.q12)
        | (b.q12 == c.q12) | (b.q12 == d.q12) | (c.q12 == d.q12);
    if overlaps { 1 } else if repeated { 2 } else { 3 }
}
