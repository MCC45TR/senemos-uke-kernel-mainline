// SPDX-License-Identifier: GPL-2.0-only

//! FourSemi playback calibration for the Uke Q6APM in-band SET_CFG buffer.
//! No PCM access, retained state, or transport. The caller owns DSP admission.

#[path = "uke_fs19xx_pal_fields.rs"]
mod fields;

// The caller already authenticated the preset. Check the expected model
// layout separately before relying on the family-specific trim default.
// This cannot establish the state or lifetime of a live DSP instance.
#[inline(always)]
fn initial_model(preset: &[u8; 5360]) -> bool {
    const FIRST: usize = 2744;
    const STRIDE: usize = 588;
    #[inline(always)]
    fn lane<const START: usize>(p: &[u8; 5360]) -> bool {
        let word = |i: usize| u32::from_le_bytes([p[i], p[i + 1], p[i + 2], p[i + 3]]);
        // The two divisors are distinct from the staged resistance.
        word(START + 232) == 257
            && word(START + 240) == 19469
            && (0x2000..=0x32000).contains(&word(START + 244))
    }
    preset[42..46] == [0x29; 4]
        && preset[2716..2720] == [7, 0, 1, 0]
        && lane::<FIRST>(preset)
        && lane::<{ FIRST + STRIDE }>(preset)
        && lane::<{ FIRST + 2 * STRIDE }>(preset)
        && lane::<{ FIRST + 3 * STRIDE }>(preset)
}

/// Fill the final 36-byte body and its four alignment bytes in place.
///
/// # Safety
///
/// The C caller holds the provisioning mutex. It supplies four aligned
/// native-endian masks, four 24-byte records and the immutable 5360-byte
/// authenticated preset. The preset remains locked for the entire call.
/// The destination is an exclusive, initialized 40-byte packet region,
/// disjoint from all inputs. The exclusive attempt byte lives outside the
/// erasable provisioning state. All regions are disjoint and valid for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uke_fs19xx_pal_encode(
    positions: *const u32,
    records: *const u8,
    tuning: *const u8,
    body: *mut u8,
    attempted: *mut u8,
) -> bool {
    // SAFETY: The caller owns the attempt byte under the same mutex.
    let attempted = unsafe { &mut *attempted };
    if *attempted != 0 {
        return false;
    }

    // SAFETY: The locked, immutable input arrays satisfy the contract above.
    if !initial_model(unsafe { &*tuning.cast::<[u8; 5360]>() }) {
        return false;
    }
    // SAFETY: The caller also holds the masks and records under this lock.
    let Some([a, b, c, d]) = (unsafe { fields::checked(positions, records) }) else {
        return false;
    };

    // Reserve before publication. A timeout cannot establish non-delivery.
    // Graph close or reprovisioning must never clear this byte.
    *attempted = 1;
    // SAFETY: The packet has ten initialized four-byte words, exclusively held.
    let out = unsafe { &mut *body.cast::<[[u8; 4]; 10]>() };
    // Version 0, count 4. Preserve file ordinals, never sort by numeric mask.
    out[0] = [0, 0, 4, 0];
    out[1] = [0; 4];
    out[2] = a.q12;
    out[3] = [0; 4];
    out[4] = b.q12;
    out[5] = [0; 4];
    out[6] = c.q12;
    out[7] = [0; 4];
    out[8] = d.q12;
    out[9] = [0; 4];
    true
}
