// SPDX-License-Identifier: GPL-2.0-only
//! NT36532 CSOT stylus matrix decoder for Uke.
//!
//! The measured M80P layout is described by popisec/omarchy-xiaomi-pad7-uke
//! revision 9a4e6202, LAPIZ-20261018 sections 17 and 18. Use the selected
//! panel electrode maps, with fixed-point interpolation and no floating point.
#![cfg_attr(not(CONFIG_RUST), no_std)]

const SIZE: usize = 0x1438;
const UNIT: i64 = 4096;

#[repr(C)]
#[derive(Default)]
struct Point {
    counter: u16,
    x: u16,
    y: u16,
    present: u16,
    touch: u16,
}

fn word(f: &[u8], offset: usize) -> u16 {
    u16::from_le_bytes([f[offset], f[offset + 1]])
}

fn signal(f: &[u8], offset: usize) -> i64 {
    i64::from(word(f, offset) as i16)
}

fn axis(map: &[u32], pos: i64, max: u32) -> Option<u16> {
    if map.windows(2).any(|v| v[0] >= v[1]) || *map.last()? > max || pos < 0 {
        return None;
    }
    let i = (pos / UNIT) as usize;
    let a = i64::from(*map.get(i)?);
    let b = map.get(i + 1).map_or(a, |v| i64::from(*v));
    Some((a + ((b - a) * (pos % UNIT) + UNIT / 2) / UNIT) as u16)
}

fn plane_peak(f: &[u8]) -> Option<i64> {
    let value = |i: usize| signal(f, 2 * i);
    let mut k = 0;
    for i in 1..60 {
        if value(i) > value(k) {
            k = i;
        }
    }
    if value(k) <= 0 || (1..60).all(|i| value(i) == value(0)) {
        return None;
    }
    let mut pos = k as i64 * UNIT;
    if k > 0 && k < 59 {
        let left = value(k - 1);
        let right = value(k + 1);
        let curvature = 2 * value(k) - left - right;
        if curvature > 0 {
            pos += (right - left) * UNIT / (2 * curvature);
        }
    }
    Some(pos)
}

fn decode(f: &[u8], columns: &[u32; 60], rows: &[u32; 40]) -> Option<Point> {
    if f.len() != SIZE
        || f[0] != 0xa5
        || word(f, 8) != 0x509
        || word(f, 10) != 0
        || word(f, 12) != !word(f, 4)
        || word(f, 16) != !0x509
        || word(f, 18) != 0xffff
        || !matches!(word(f, 0x44), 0 | 16)
    {
        return None;
    }
    // The same complete payload check as for finger scans. The length
    // (0x509 32-bit words) fills the original SPI buffer exactly.
    let sum = f[20..]
        .chunks_exact(2)
        .fold(word(f, 4), |a, w| a.wrapping_add(word(w, 0)));
    if sum != 0 {
        return None;
    }
    let mut point = Point {
        counter: word(f, 2),
        ..Point::default()
    };
    let mut profile = [0i64; 40];
    let mut peak = 0;
    let mut center = 0;
    for r in 0..40 {
        for c in 0..12 {
            let v = signal(f, 0x64 + 24 * r + 2 * c);
            peak = peak.max(v);
            profile[r] += v.max(0);
        }
        if profile[r] > profile[center] {
            center = r;
        }
    }
    if peak <= 80 {
        return Some(point);
    }
    let lo = center.saturating_sub(2);
    let area = &profile[lo..(center + 3).min(40)];
    let base = *area.iter().min()?;
    let mut moment = 0;
    let mut weight = 0;
    for (i, &value) in area.iter().enumerate() {
        weight += value - base;
        moment += (value - base) * (lo + i) as i64;
    }
    if weight == 0 {
        return None;
    }
    let mut total = 0;
    for plane in f[0x424..0x7e4].chunks_exact(120) {
        total += plane_peak(plane)?;
    }
    point.x = axis(columns, total / 8, 31999)?;
    point.y = axis(rows, moment * UNIT / weight, 21359)?;
    point.present = 1;
    point.touch = u16::from(word(f, 0x44) == 16);
    Some(point)
}

// The SPI driver owns the complete scan and both maps under io_lock.
// Output is disjoint, writable and aligned. Do not retain borrowed buffers.
#[no_mangle]
unsafe extern "C" fn nvt_uke_pen_decode(
    p: *const u8,
    n: usize,
    x: *const u32,
    y: *const u32,
    out: *mut Point,
) -> bool {
    if n != SIZE || p.is_null() || x.is_null() || y.is_null() || out.is_null() {
        return false;
    }
    // SAFETY: the C caller supplies SIZE bytes and the two fixed-size arrays.
    let result = unsafe {
        decode(
            core::slice::from_raw_parts(p, SIZE),
            &*x.cast::<[u32; 60]>(),
            &*y.cast::<[u32; 40]>(),
        )
    };
    if let Some(point) = result {
        // SAFETY: caller supplies one live struct nvt_uke_pen.
        unsafe { out.write(point) };
        return true;
    }
    false
}
