// SPDX-License-Identifier: GPL-2.0-only

//! Shared, transport-independent check of the four staged host records.

#[repr(C)]
pub(super) struct Record {
    pub(super) q12: [u8; 4],
    reserved: [u8; 20],
}

const _: () = assert!(core::mem::size_of::<Record>() == 24);
const _: () = assert!(core::mem::align_of::<Record>() == 1);

impl Record {
    #[inline(always)]
    fn valid(&self) -> bool {
        let r = u32::from_le_bytes(self.q12);
        (0x2000..=0x32000).contains(&r) && self.reserved == [0; 20]
    }
}

/// # Safety
///
/// Both arrays must stay valid and immutable for the returned borrow.
/// The positions are four aligned u32 words. The records occupy 96 bytes.
#[inline(always)]
pub(super) unsafe fn checked<'a>(
    positions: *const u32,
    records: *const u8,
) -> Option<&'a [Record; 4]> {
    // SAFETY: Record has byte alignment and all bit patterns are valid.
    let src = unsafe { &*records.cast::<[Record; 4]>() };
    let [a, b, c, d] = src;
    // SAFETY: The caller holds four aligned, initialized words.
    let masks = unsafe { &*positions.cast::<[u32; 4]>() };
    if *masks != [2, 1, 8, 4] || !a.valid() || !b.valid() || !c.valid() || !d.valid() {
        return None;
    }
    Some(src)
}

// The caller already authenticated the preset. Check the expected model
// layout separately before relying on the family-specific trim default.
// This cannot establish the state or lifetime of a live DSP instance.
#[inline(always)]
pub(super) fn initial_model(preset: &[u8; 5360]) -> bool {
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
