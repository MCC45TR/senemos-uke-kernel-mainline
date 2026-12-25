// SPDX-License-Identifier: GPL-2.0-only
//! Optional broad edge contact rejection for the NT36532 Uke matrix.
#![cfg_attr(not(CONFIG_RUST), no_std)]

const WIDTH: usize = 60;
const HEIGHT: usize = 40;
const NODES: usize = WIDTH * HEIGHT;
const ROOT: u16 = 1 << 15;
const EDGE: u16 = 1 << 14;
const SIZE: u16 = EDGE - 1;
const _: () = assert!(NODES < SIZE as usize);

// Each non-root stores a parent index. Root words carry size and boundary
// membership. Union by size bounds the depth even on a saturated matrix.
fn root(work: &[u16; NODES], mut i: usize) -> usize {
    while work[i] & ROOT == 0 {
        i = usize::from(work[i]);
    }
    i
}

fn join(work: &mut [u16; NODES], a: usize, b: usize) {
    let (mut a, mut b) = (root(work, a), root(work, b));
    if a == b {
        return;
    }
    if work[a] & SIZE < work[b] & SIZE {
        core::mem::swap(&mut a, &mut b);
    }
    work[a] = (work[a] | (work[b] & EDGE)) + (work[b] & SIZE);
    work[b] = a as u16;
}

fn components(delta: &[i32; NODES], work: &mut [u16; NODES], floor: i32) -> bool {
    if !(0..WIDTH).any(|x| delta[x] >= floor || delta[NODES - WIDTH + x] >= floor)
        && !(1..HEIGHT - 1)
            .any(|y| delta[y * WIDTH] >= floor || delta[y * WIDTH + WIDTH - 1] >= floor)
    {
        return false;
    }

    // Count only orthogonally connected nodes at the existing hold gate.
    // Weak bridges and diagonal neighbours must not join separate fingers.
    for (i, &value) in delta.iter().enumerate() {
        if value < floor {
            continue;
        }
        let x = i % WIDTH;
        let edge = x == 0 || x == WIDTH - 1 || i < WIDTH || i >= NODES - WIDTH;
        work[i] = ROOT | if edge { EDGE } else { 0 } | 1;
        if x != 0 && delta[i - 1] >= floor {
            join(work, i, i - 1);
        }
        if i >= WIDTH && delta[i - WIDTH] >= floor {
            join(work, i, i - WIDTH);
        }
    }
    true
}

fn broad(group: u16, limit: u16) -> bool {
    group & EDGE != 0 && group & SIZE > limit
}

fn rejected(
    delta: &[i32; NODES],
    work: &mut [u16; NODES],
    peaks: &[u16],
    floor: i32,
    limit: u16,
) -> u16 {
    // With one peak the existing per-basin limit already applies.
    if peaks.len() < 2 || !components(delta, work, floor) {
        return 0;
    }
    let mut mask = 0;
    for (slot, &node) in peaks.iter().enumerate() {
        let i = usize::from(node);
        if i < NODES && delta[i] >= floor {
            let group = work[root(work, i)];
            if broad(group, limit) {
                mask |= 1 << slot;
            }
        }
    }
    mask
}

// SAFETY: matrix processing owns the arrays under io_lock. The C caller
// passes distinct aligned buffers. The old ascent forest is dead here.
#[no_mangle]
unsafe extern "C" fn nvt_uke_edge_mask(
    delta: *const i32,
    work: *mut u16,
    nodes: usize,
    peaks: *const u16,
    count: usize,
    floor: i32,
    limit: u16,
) -> u16 {
    if nodes != NODES || count > 10 || delta.is_null() || work.is_null() || peaks.is_null() {
        return 0;
    }
    // SAFETY: the checked dimensions and caller contract cover every borrow.
    unsafe {
        rejected(
            &*delta.cast::<[i32; NODES]>(),
            &mut *work.cast::<[u16; NODES]>(),
            core::slice::from_raw_parts(peaks, count),
            floor,
            limit,
        )
    }
}

// SAFETY: the matrix owns disjoint arrays under io_lock. No weighted
// sum has been computed yet. The C caller can discard all ascent links.
#[no_mangle]
unsafe extern "C" fn nvt_uke_edge_retry(
    delta: *const i32,
    work: *mut u16,
    nodes: usize,
    floor: i32,
    limit: u16,
) -> bool {
    if nodes != NODES || delta.is_null() || work.is_null() {
        return false;
    }
    // SAFETY: the checked size and matrix ownership cover both borrows.
    let (delta, work) = unsafe {
        (
            &*delta.cast::<[i32; NODES]>(),
            &mut *work.cast::<[u16; NODES]>(),
        )
    };
    if !components(delta, work, floor) {
        return false;
    }
    // Copy a complete root word to each member. Later walks may stop
    // at that copy and still observe the original size and edge flag.
    let mut found = false;
    for (i, &value) in delta.iter().enumerate() {
        if value >= floor {
            let group = work[root(work, i)];
            work[i] = group;
            found |= broad(group, limit);
        }
    }
    if found {
        for (entry, &value) in work.iter_mut().zip(delta) {
            if value >= floor {
                *entry = u16::from(broad(*entry, limit));
            }
        }
    }
    found
}
