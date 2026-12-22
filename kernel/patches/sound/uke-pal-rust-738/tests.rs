// SPDX-License-Identifier: GPL-2.0-only

#[path = "uke_fs19xx_pal_input.rs"]
mod input;
#[path = "uke_fs19xx_pal.rs"]
mod pal;

extern "C" {
    fn exercise_prepare();
}

const MASKS: [u32; 4] = [2, 1, 8, 4];
const VALUES: [u32; 4] = [0x2000, 0x12345, 0x27381, 0x32000];

fn records(values: [u32; 4]) -> [u8; 96] {
    let mut src = [0; 96];
    for (i, v) in values.iter().enumerate() {
        src[i * 24..i * 24 + 4].copy_from_slice(&v.to_le_bytes());
    }
    src
}

fn check(masks: [u32; 4], input: [u8; 96], expected: Option<[u32; 4]>) {
    let mut src = [0x27; 98];
    let mut dst = [0xa5; 42];
    src[1..97].copy_from_slice(&input);
    let before = src;
    // SAFETY: The live reader sees the same fixed-size, valid inputs.
    let matches = unsafe { input::uke_fs19xx_pal_input(masks.as_ptr(), src[1..].as_ptr()) };
    assert_eq!(matches, expected.is_some());
    assert_eq!(src, before);
    let mut attempted = 0;
    // SAFETY: Inputs are valid, destinations are disjoint and both byte
    // buffers have one extra byte at each end to check for overruns.
    let ok = unsafe {
        pal::uke_fs19xx_pal_encode(
            masks.as_ptr(),
            src[1..].as_ptr(),
            model_preset().as_ptr(),
            dst[1..].as_mut_ptr(),
            &mut attempted,
        )
    };
    assert_eq!(src, before);
    assert_eq!(ok, expected.is_some());
    assert_eq!(attempted, u8::from(ok));
    let mut reference = [0xa5; 42];
    if let Some(values) = expected {
        reference[1..41].fill(0);
        reference[3] = 4;
        for (i, v) in values.iter().enumerate() {
            let start = 9 + 8 * i;
            reference[start..start + 4].copy_from_slice(&v.to_le_bytes());
        }
    }
    assert_eq!(dst, reference);
}

#[test]
fn preserve_ordinals_and_reject_relabeling() {
    let mut permutations = 0;
    for a in 0..4 {
        for b in 0..4 {
            for c in 0..4 {
                for d in 0..4 {
                    let indices = [a, b, c, d];
                    let labels = indices.map(|i| MASKS[i]);
                    check(labels, records(VALUES), (labels == MASKS).then_some(VALUES));
                    if labels.iter().fold(0, |acc, v| acc | *v) == 15 {
                        let values = indices.map(|i| VALUES[i]);
                        check(MASKS, records(values), Some(values));
                        permutations += 1;
                    }
                }
            }
        }
    }
    assert_eq!(permutations, 24);
}

#[test]
fn reject_before_first_write() {
    for i in 0..4 {
        for invalid in [0, 0x1fff, 0x32001, 0x80000000, u32::MAX] {
            let mut values = VALUES;
            values[i] = invalid;
            check(MASKS, records(values), None);
        }
        for j in 4..24 {
            let mut src = records(VALUES);
            src[i * 24 + j] = 1;
            check(MASKS, src, None);
        }
        for invalid in [0, 3, 16, u32::MAX] {
            let mut masks = MASKS;
            masks[i] = invalid;
            check(masks, records(VALUES), None);
        }
    }
}

#[test]
fn no_retry_with_a_new_destination() {
    let src = records(VALUES);
    for mut attempted in [1, 2, u8::MAX] {
        let mut dst = [0xaa; 40];
        // SAFETY: All fixed-size regions are separate and live.
        let ok = unsafe {
            pal::uke_fs19xx_pal_encode(
                MASKS.as_ptr(),
                src.as_ptr(),
                model_preset().as_ptr(),
                dst.as_mut_ptr(),
                &mut attempted,
            )
        };
        assert!(!ok);
        assert_eq!(dst, [0xaa; 40]);
    }
}

#[test]
fn packet_and_fault_handling() {
    // SAFETY: The fixture uses synthetic data and no transport or device.
    unsafe { exercise_prepare() };
}

#[test]
fn compare_whole_model_tuples_in_place() {
    let mut preset = [0u8; 5360];
    let mut host = records(VALUES);
    for (i, word) in VALUES.iter().enumerate() {
        let at = 2744 + i * 588 + 244;
        preset[at..at + 4].copy_from_slice(&word.to_le_bytes());
    }
    let classify = |masks: &[u32; 4], source: &[u8; 96], coil: &[u8; 96]| {
        // SAFETY: The three arrays and preset are immutable and correctly sized.
        unsafe {
            input::uke_fs19xx_pal_model(
                masks.as_ptr(),
                source.as_ptr(),
                preset.as_ptr(),
                coil.as_ptr(),
            )
        }
    };
    let mut coil = records(VALUES);
    for lane in coil.chunks_exact_mut(24) {
        lane[4..].fill(0x5a);
    }
    assert_eq!(classify(&MASKS, &host, &coil), 4);
    for i in 0..4 {
        let mut reordered = VALUES;
        reordered.swap(i, (i + 1) % 4);
        assert_eq!(classify(&MASKS, &host, &records(reordered)), 1);
        let mut masks = MASKS;
        masks.swap(i, (i + 1) % 4);
        assert_eq!(classify(&masks, &host, &coil), 0);
        let mut different = VALUES;
        different[i] ^= 1;
        if different[i] > 0x32000 {
            different[i] = 0x31fff;
        }
        let changed = records(different);
        assert_eq!(classify(&MASKS, &changed, &coil), 3);
        assert_eq!(classify(&MASKS, &changed, &changed), 2);
        for pad in 4..24 {
            host[24 * i + pad] = 0x7f;
            assert_eq!(classify(&MASKS, &host, &coil), 0);
            host[24 * i + pad] = 0;
        }
    }
}

#[test]
fn distinguish_temperature_consistency_from_equality() {
    let check = |host: u32, reference: u32, estimate: u32, temp: i32, coeff: u32| {
        let staged = records([host; 4]);
        let mut preset = [0u8; 5360];
        let mut reply = records([estimate; 4]);
        for i in 0..4 {
            let at = 2988 + 588 * i;
            preset[at..at + 4].copy_from_slice(&reference.to_le_bytes());
            preset[at - 12..at - 8].copy_from_slice(&coeff.to_le_bytes());
            reply[24 * i + 4..24 * i + 8].copy_from_slice(&temp.to_le_bytes());
        }
        // SAFETY: All inputs have the fixed lengths and live through the comparison.
        unsafe {
            input::uke_fs19xx_pal_model(
                MASKS.as_ptr(),
                staged.as_ptr(),
                preset.as_ptr(),
                reply.as_ptr(),
            )
        }
    };
    const T: i32 = 102400;
    assert_eq!(check(31000, 30000, 31000, T, 257), 0x202);
    assert_eq!(check(31000, 30000, 30000, T, 257), 0x303);
    assert_eq!(check(31000, 30000, 30001, T, 257), 0x301);
    assert_eq!(check(31000, 30000, 30999, T - 255, 257), 0x201);
    assert_eq!(check(31000, 30000, 29999, T - 255, 257), 0x301);
    assert_eq!(check(29999, 30000, 30000, T, 257), 0x403);
    assert_eq!(check(29999, 30000, 30000, T - 1, 257), 0x103);
    assert_eq!(check(30000, 30000, 30000, T, 257), 0x404);
    assert_eq!(check(31000, 30000, 30000, i32::MAX, 257), 0x103);
    assert_eq!(check(31000, 30000, 30000, i32::MIN, 257), 0x103);
    assert_eq!(check(31000, 30000, 30000, T, 0), 3);
    assert_eq!(check(31000, 30000, 30000, T, 256), 3);
    assert_eq!(check(31000, 0, 31000, T, 257), 2);
    assert_eq!(check(31000, 30000, 0x80000, T, 257), 1);
    assert_eq!(check(8192, 30000, 65536, T, 257), 1);
    assert_eq!(check(8192, 30000, 65535, T, 257), 0x101);
}

fn model_preset() -> [u8; 5360] {
    let mut p = [0; 5360];
    p[32..34].copy_from_slice(&4u16.to_le_bytes());
    for (i, id) in [1u16, 11, 36, 34, 7].into_iter().enumerate() {
        p[48 + 2 * i..50 + 2 * i].copy_from_slice(&id.to_le_bytes());
    }
    p[80..84].copy_from_slice(&5u32.to_le_bytes());
    for (off, id) in [(84, 1u16), (1736, 11), (5096, 34), (5340, 36)] {
        p[off..off + 2].copy_from_slice(&id.to_le_bytes());
        p[off + 2] = 1;
    }
    p[42..46].fill(0x29);
    p[2716..2720].copy_from_slice(&[7, 0, 1, 0]);
    for i in 0..4 {
        let base = 2744 + i * 588;
        for (offset, v) in [(232, 257_u32), (240, 19469), (244, VALUES[i])] {
            p[base + offset..base + offset + 4].copy_from_slice(&v.to_le_bytes());
        }
    }
    p
}

#[test]
fn check_all_bootstrap_lanes_before_reserving() {
    let records = records(VALUES);
    let mut preset = model_preset();
    let mut attempted = 0;
    let mut dst = [0xa5; 40];
    let lanes = (0..4).flat_map(|i| {
        let start = 2744 + 588 * i;
        (start + 232..start + 236).chain(start + 240..start + 244)
    });
    let headers = [
        32..34,
        42..46,
        48..60,
        80..88,
        1736..1740,
        2716..2720,
        5096..5100,
        5340..5344,
    ];
    for offset in headers.into_iter().flatten().chain(lanes) {
        for bit in 0..8 {
            preset[offset] ^= 1 << bit;
            // SAFETY: The five fixed-size buffers are disjoint and live.
            assert!(!unsafe {
                pal::uke_fs19xx_pal_encode(
                    MASKS.as_ptr(),
                    records.as_ptr(),
                    preset.as_ptr(),
                    dst.as_mut_ptr(),
                    &mut attempted,
                )
            });
            assert_eq!(attempted, 0);
            assert_eq!(dst, [0xa5; 40]);
            preset[offset] ^= 1 << bit;
        }
    }
    for lane in 0..4 {
        let offset = 2744 + 588 * lane + 244;
        for invalid in [0, 8191, 204801, u32::MAX] {
            let mut bad = preset;
            bad[offset..offset + 4].copy_from_slice(&invalid.to_le_bytes());
            // SAFETY: Same array sizes and exclusive destinations.
            assert!(!unsafe {
                pal::uke_fs19xx_pal_encode(
                    MASKS.as_ptr(),
                    records.as_ptr(),
                    bad.as_ptr(),
                    dst.as_mut_ptr(),
                    &mut attempted,
                )
            });
            assert_eq!(attempted, 0);
            assert_eq!(dst, [0xa5; 40]);
        }
    }
}

#[test]
fn compare_direct_reference_reply() {
    let host = [0x2100u32, 0x2101, 0x2102, 0x2103];
    let preset = model_preset();
    let src = records(host);
    let check = |words: [u32; 4], count: u16, src: &[u8; 96], preset: &[u8; 5360]| {
        let mut reply = [0xa5; 37];
        reply[3..5].copy_from_slice(&count.to_le_bytes());
        for (i, word) in words.iter().enumerate() {
            reply[9 + i * 8..13 + i * 8].copy_from_slice(&word.to_le_bytes());
        }
        // SAFETY: Complete immutable records, preset and unaligned 36-byte reply.
        unsafe {
            input::uke_fs19xx_pal_r25(
                MASKS.as_ptr(),
                src.as_ptr(),
                preset.as_ptr(),
                reply[1..].as_ptr(),
            )
        }
    };
    assert_eq!(check(VALUES, 4, &src, &preset), 3);
    assert_eq!(check(VALUES, 4, &records(VALUES), &preset), 4);
    for c in [0, 1, 3, 5, 260, u16::MAX] {
        assert_eq!(check(host, c, &src, &preset), 0);
    }
    for i in 0..4 {
        for x in [0, 0x1fff, 0x32001, u32::MAX] {
            let mut bad = host;
            bad[i] = x;
            assert_eq!(check(bad, 4, &src, &preset), 0);
        }
        let mut bad = src;
        bad[i * 24 + 23] = 1;
        assert_eq!(check(host, 4, &bad, &preset), 0);
        let mut bad_model = preset;
        bad_model[2744 + 588 * i + 240] ^= 1;
        assert_eq!(check(host, 4, &src, &bad_model), 0);
    }
    // All 256 selections, including the 24 permutations and duplicated lanes.
    for order in 0..256usize {
        let values = core::array::from_fn(|i| host[(order >> (2 * i)) & 3]);
        assert_eq!(
            check(values, 4, &src, &preset),
            if values == host { 2 } else { 1 }
        );
    }
}

#[test]
fn profile_reload_does_not_grant_another_attempt() {
    let src = records([0x3400, 0x3500, 0x3600, 0x3700]);
    let preset = model_preset();
    let mut attempted = 0;
    let mut packet = [0; 40];
    let mut encode = |dst: &mut [u8; 40]| {
        // SAFETY: All inputs have fixed sizes and disjoint storage.
        unsafe {
            pal::uke_fs19xx_pal_encode(
                MASKS.as_ptr(),
                src.as_ptr(),
                preset.as_ptr(),
                dst.as_mut_ptr(),
                &mut attempted,
            )
        }
    };
    assert!(encode(&mut packet));
    let observe = |reply: &[u8; 40]| {
        // SAFETY: The reader borrows only the first 36 bytes.
        unsafe {
            input::uke_fs19xx_pal_r25(
                MASKS.as_ptr(),
                src.as_ptr(),
                preset.as_ptr(),
                reply.as_ptr(),
            )
        }
    };
    // A later read can differ even with the same immutable host inputs.
    // Simulate every subset replaced by preset values across two reads.
    for mask in 0..16 {
        let mut reply = packet;
        assert_eq!(observe(&reply), 2);
        for (i, v) in VALUES.iter().enumerate() {
            if (mask & (1 << i)) != 0 {
                reply[8 + 8 * i..12 + 8 * i].copy_from_slice(&v.to_le_bytes());
            }
        }
        assert_eq!(
            observe(&reply),
            match mask {
                0 => 2,
                15 => 3,
                _ => 1,
            }
        );
        let mut next = [0xa5; 40];
        assert!(!encode(&mut next));
        assert_eq!(next, [0xa5; 40]);
    }
    assert_eq!(attempted, 1);
}

#[test]
fn classify_reference_separation() {
    let mut preset = model_preset();
    let check = |words, tuning: &[u8; 5360]| {
        let src = records(words);
        // SAFETY: The fixture owns every complete immutable input.
        unsafe { input::uke_fs19xx_pal_separation(MASKS.as_ptr(), src.as_ptr(), tuning.as_ptr()) }
    };
    for mask in 0..16 {
        let host = core::array::from_fn(|i| if mask & (1 << i) == 0 {
            0x3000 + i as u32
        } else {
            VALUES[i]
        });
        assert_eq!(check(host, &preset), if mask == 0 { 3 } else { 1 });
    }
    for i in 0..4 {
        for j in 0..4 {
            let mut host = [0x3000, 0x3100, 0x3200, 0x3300];
            host[i] = host[j];
            assert_eq!(check(host, &preset), if i == j { 3 } else { 2 });
        }
    }
    assert_eq!(check([0; 4], &preset), 0);
    preset[42] ^= 1;
    assert_eq!(check(VALUES, &preset), 0);
}
