// SPDX-License-Identifier: GPL-2.0-only

//! FourSemi playback calibration for the Uke Q6APM in-band SET_CFG buffer.
//! No PCM access, retained state, or transport. The caller owns DSP admission.

#[repr(C)]
struct Record {
    q12: [u8; 4],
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

/// Fill the final 36-byte body and its four alignment bytes in place.
///
/// # Safety
///
/// The C caller holds the provisioning mutex. It supplies four aligned
/// native-endian position masks and four consecutive 24-byte staged records.
/// The destination is an exclusive, initialized 40-byte packet region,
/// disjoint from both inputs. The exclusive attempt byte lives outside the
/// erasable provisioning state. All regions are disjoint and valid for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uke_fs19xx_pal_encode(
    positions: *const u32,
    records: *const u8,
    body: *mut u8,
    attempted: *mut u8,
) -> bool {
    // SAFETY: The caller owns the attempt byte under the same mutex.
    let attempted = unsafe { &mut *attempted };
    if *attempted != 0 {
        return false;
    }

    // SAFETY: The caller establishes the array lengths and lifetime above.
    // Record and the packet words have byte alignment and no invalid bit patterns.
    let [a, b, c, d] = unsafe { &*records.cast::<[Record; 4]>() };
    // SAFETY: The four masks are aligned u32 fields in the locked state.
    let masks = unsafe { &*positions.cast::<[u32; 4]>() };
    if *masks != [2, 1, 8, 4] || !a.valid() || !b.valid() || !c.valid() || !d.valid() {
        return false;
    }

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
