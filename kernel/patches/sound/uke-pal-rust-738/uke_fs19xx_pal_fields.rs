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
