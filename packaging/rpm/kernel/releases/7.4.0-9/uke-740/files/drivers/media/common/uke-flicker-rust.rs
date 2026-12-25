// SPDX-License-Identifier: GPL-2.0-only
//! Classify ambient flicker and coordinate anti-banding for both Uke cameras.

// Kbuild supplies no_std as a crate attribute for kernel objects.
#![cfg_attr(not(CONFIG_RUST), no_std)]

/// Shared sampling and per-camera shutter policy.
pub mod camera_demand;
#[cfg(feature = "kernel-ffi")]
mod kernel_ffi;

const MAX_SAMPLES: usize = 120;
/// Size in bytes of one complete SSC waveform scan, including padding.
pub const SCAN_SIZE: usize = 1024;
const MAX_GAP_NS: u64 = 200_000_000;
const WINDOW: u8 = 5;
const VOTES: u8 = 4;
const SCALE: i64 = 127;

/// Mains frequency inferred from optical modulation at twice the line rate.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Frequency {
    /// 50 Hz mains with a 100 Hz optical component.
    Hz50,
    /// 60 Hz mains with a 120 Hz optical component.
    Hz60,
}

/// Parameters measured for the fitted waveform sensor.
pub struct Calibration {
    /// Sampling rate of the waveform in millihertz.
    pub sample_rate_millihz: u32,
    /// Minimum accepted modulation in parts per million.
    pub minimum_modulation_ppm: u32,
    /// Sensor sample threshold at which clipping invalidates the waveform.
    pub saturation: i32,
}

/// Fixed-size waveform classifier with consecutive voting windows.
pub struct Detector {
    calibration: Calibration,
    waves: [[[i16; MAX_SAMPLES]; 2]; 2],
    last_tick: u64,
    last_arrival: u64,
    packets: u8,
    votes: [u8; 2],
    candidate: Option<Frequency>,
    confirmed: Option<Frequency>,
}

impl Detector {
    /// Prepare both reference waveforms, returning None for unsupported calibration.
    pub fn new(calibration: Calibration) -> Option<Self> {
        if calibration.sample_rate_millihz <= 240_000
            || calibration.sample_rate_millihz > MAX_SAMPLES as u32 * 40_000
            || !(1..=1_000_000).contains(&calibration.minimum_modulation_ppm)
            || calibration.saturation <= 0
        {
            return None;
        }
        let mut waves = [[[0; MAX_SAMPLES]; 2]; 2];
        for (pair, optical_hz) in waves.iter_mut().zip([100, 120]) {
            let phase_step =
                ((optical_hz * 1_000u64) << 32) / u64::from(calibration.sample_rate_millihz);
            let mut phase = 0u32;
            let [sine, cosine] = pair;
            for (s, c) in sine.iter_mut().zip(cosine) {
                *s = sin_phase(phase);
                *c = sin_phase(phase.wrapping_add(1 << 30));
                phase = phase.wrapping_add(phase_step as u32);
            }
        }
        Some(Self {
            calibration,
            waves,
            last_tick: 0,
            last_arrival: 0,
            packets: 0,
            votes: [0; 2],
            candidate: None,
            confirmed: None,
        })
    }

    /// Return the last confirmed selection for the current sampling epoch.
    pub fn confirmed(&self) -> Option<Frequency> {
        self.confirmed
    }

    /// Discard timing, votes and frequency selection before a new epoch.
    pub fn reset(&mut self) {
        self.invalidate();
        self.last_tick = 0;
        self.last_arrival = 0;
    }

    /// Feed one scan from the exact Source592 layout. The caller supplies arrival-clock ordering.
    pub fn ingest(&mut self, scan: &[u8; SCAN_SIZE]) -> Option<Frequency> {
        let count = read_u32(scan, 512) as usize;
        let status = read_u32(scan, 524);
        let tick = read_u64(scan, 528);
        let arrival = read_u64(scan, 536);
        if !(1..=MAX_SAMPLES).contains(&count)
            || status > 3
            || tick <= self.last_tick
            || arrival <= self.last_arrival
            || arrival > i64::MAX as u64
            || scan[count * 4..512].iter().any(|value| *value != 0)
            || scan[544..].iter().any(|value| *value != 0)
        {
            self.invalidate();
            return None;
        }
        if self.last_arrival != 0 && arrival - self.last_arrival > MAX_GAP_NS {
            // Expire unacknowledged shutter changes. Each stream keeps its applied setting.
            self.reset();
        }
        self.last_tick = tick;
        self.last_arrival = arrival;
        if status == 0 {
            if let Some(frequency) = self.classify(scan, count) {
                let index = usize::from(frequency == Frequency::Hz60);
                self.votes[index] += 1;
            }
        }
        self.packets += 1;
        // Once the current selection cannot win this window, a retry or a
        // joining camera must wait for two qualified windows again.
        if let Some(active) = self.confirmed {
            let index = usize::from(active == Frequency::Hz60);
            if self.packets - self.votes[index] > WINDOW - VOTES {
                self.confirmed = None;
            }
        }
        if self.packets != WINDOW {
            return None;
        }
        let vote = match self.votes {
            [votes, _] if votes >= VOTES => Some(Frequency::Hz50),
            [_, votes] if votes >= VOTES => Some(Frequency::Hz60),
            _ => None,
        };
        let changed = vote.is_some() && vote == self.candidate && vote != self.confirmed;
        if changed {
            self.confirmed = vote;
        }
        self.candidate = vote;
        self.packets = 0;
        self.votes = [0; 2];
        if changed {
            vote
        } else {
            None
        }
    }

    // Drop pending decisions without allowing old tick or arrival values to replay.
    fn invalidate(&mut self) {
        self.confirmed = None;
        self.candidate = None;
        self.packets = 0;
        self.votes = [0; 2];
    }

    fn classify(&self, scan: &[u8; SCAN_SIZE], count: usize) -> Option<Frequency> {
        if count as u32 * 40_000 < self.calibration.sample_rate_millihz {
            return None;
        }
        let mut signal = [0i32; MAX_SAMPLES];
        let mut sum = 0i64;
        for (index, value) in signal[..count].iter_mut().enumerate() {
            *value = read_u32(scan, index * 4) as i32;
            if *value < 0 || *value >= self.calibration.saturation {
                return None;
            }
            sum += i64::from(*value);
        }
        let mean = sum / count as i64;
        let peak = signal[..count]
            .iter()
            .map(|v| (i64::from(*v) - mean).abs())
            .max()?;
        if mean == 0 || peak == 0 {
            return None;
        }
        let mut normalized = [0i16; MAX_SAMPLES];
        for (scaled, raw) in normalized[..count].iter_mut().zip(&signal[..count]) {
            *scaled = (SCALE * (i64::from(*raw) - mean) / peak) as i16;
        }
        let values = &normalized[..count];
        let data = Moments::of(values);
        let energy = covariance(values, data, values, data);
        let modulation = i128::from(mean)
            * i128::from(self.calibration.minimum_modulation_ppm)
            * i128::from(SCALE);
        let amplitude = i128::from(peak) * 1_000_000;
        if energy <= 0
            || i128::from(energy) * amplitude * amplitude < count as i128 * modulation * modulation
        {
            return None;
        }
        let first = score(
            values,
            data,
            energy,
            [&self.waves[0][0][..count], &self.waves[0][1][..count]],
        );
        let second = score(
            values,
            data,
            energy,
            [&self.waves[1][0][..count], &self.waves[1][1][..count]],
        );
        if first >= 750 && first >= second + 200 {
            Some(Frequency::Hz50)
        } else if second >= 750 && second >= first + 200 {
            Some(Frequency::Hz60)
        } else {
            None
        }
    }
}

fn read_u32(scan: &[u8; SCAN_SIZE], at: usize) -> u32 {
    u32::from_le_bytes([scan[at], scan[at + 1], scan[at + 2], scan[at + 3]])
}

fn read_u64(scan: &[u8; SCAN_SIZE], at: usize) -> u64 {
    u64::from(read_u32(scan, at)) | (u64::from(read_u32(scan, at + 4)) << 32)
}

fn sin_phase(phase: u32) -> i16 {
    // Quarter sine at steps of pi / 128, rounded to the nearest signed Q7 value.
    const SINE: [i16; 65] = [
        0, 3, 6, 9, 12, 16, 19, 22, 25, 28, 31, 34, 37, 40, 43, 46, 49, 51, 54, 57, 60, 63, 65, 68,
        71, 73, 76, 78, 81, 83, 85, 88, 90, 92, 94, 96, 98, 100, 102, 104, 106, 107, 109, 111, 112,
        113, 115, 116, 117, 118, 120, 121, 122, 122, 123, 124, 125, 125, 126, 126, 126, 127, 127,
        127, 127,
    ];
    let index = (phase.wrapping_add(1 << 23) >> 24) as usize;
    match index {
        0..=63 => SINE[index],
        64..=127 => SINE[128 - index],
        128..=191 => -SINE[index - 128],
        _ => -SINE[256 - index],
    }
}

#[derive(Clone, Copy)]
struct Moments {
    sum: i64,
    position_product: i64,
}

impl Moments {
    fn of(values: &[i16]) -> Self {
        let n = values.len() as i64;
        let mut result = Self {
            sum: 0,
            position_product: 0,
        };
        for (i, value) in values.iter().copied().map(i64::from).enumerate() {
            result.sum += value;
            result.position_product += value * (2 * i as i64 + 1 - n);
        }
        result
    }
}

fn covariance(a: &[i16], am: Moments, b: &[i16], bm: Moments) -> i64 {
    let n = a.len() as i64;
    let dot: i64 = a
        .iter()
        .zip(b)
        .map(|(&x, &y)| i64::from(x) * i64::from(y))
        .sum();
    // Remove the projections on a constant and on the centred sample index.
    let position_energy = n * (n * n - 1) / 3;
    dot - am.sum * bm.sum / n - am.position_product * bm.position_product / position_energy
}

fn score(values: &[i16], data: Moments, energy: i64, [sine, cosine]: [&[i16]; 2]) -> u32 {
    let sm = Moments::of(sine);
    let cm = Moments::of(cosine);
    let ss = i128::from(covariance(sine, sm, sine, sm));
    let cc = i128::from(covariance(cosine, cm, cosine, cm));
    let sc = i128::from(covariance(sine, sm, cosine, cm));
    let ys = i128::from(covariance(values, data, sine, sm));
    let yc = i128::from(covariance(values, data, cosine, cm));
    let total = (ss * cc - sc * sc) * i128::from(energy);
    let explained = yc * yc * ss + ys * ys * cc - 2 * yc * ys * sc;
    if total <= 0 || explained <= 0 {
        return 0;
    }
    // Limit rounding to the low bits before dividing so the kernel needs only 64-bit division.
    let total = total as u128;
    let shift = 74u32.saturating_sub(total.leading_zeros());
    let scaled = (total >> shift) as u64;
    let numerator = ((explained as u128).min(total) >> shift) as u64;
    (numerator * 1000 / scaled) as u32
}
