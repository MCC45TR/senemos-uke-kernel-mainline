// SPDX-License-Identifier: GPL-2.0-only
use super::*;
use camera_demand::{Camera, CameraDemand, Device, PowerLine};
use Camera::{Front, Rear};

#[derive(Default)]
struct Sensors {
    reject: Option<Camera>,
    writes: [usize; 2],
    active: bool,
}

impl Device for Sensors {
    type Error = ();
    fn start_samples(&mut self) -> Result<(), ()> {
        assert!(!self.active);
        self.active = true;
        Ok(())
    }
    fn stop_samples(&mut self) {
        assert!(self.active);
        self.active = false;
    }
    fn set_shutter_frequency(&mut self, camera: Camera, _: Option<Frequency>) -> Result<(), ()> {
        if self.reject == Some(camera) {
            return Err(());
        }
        self.writes[camera as usize] += 1;
        Ok(())
    }
}

fn scan(n: u64, hz: u64) -> [u8; SCAN_SIZE] {
    let mut packet = [0u8; SCAN_SIZE];
    for i in 0..60 {
        let phase = ((i as u64 * hz) << 32) / 1200;
        let raw = 30000 + i32::from(sin_phase(phase as u32)) * 50;
        packet[4 * i..4 * i + 4].copy_from_slice(&raw.to_le_bytes());
    }
    packet[512..516].copy_from_slice(&60u32.to_le_bytes());
    packet[528..536].copy_from_slice(&n.to_le_bytes());
    packet[536..544].copy_from_slice(&(n * 50_000_000).to_le_bytes());
    packet
}

#[test]
fn requalify_after_ssc_restart() {
    for (good, failed) in [(Front, Rear), (Rear, Front)] {
        for (hz, first) in [(100, Frequency::Hz50), (120, Frequency::Hz60)] {
            for (next, expected) in [(100, Frequency::Hz50), (120, Frequency::Hz60)] {
                let mut demand = CameraDemand::new(Some(Calibration {
                    sample_rate_millihz: 1_200_000,
                    minimum_modulation_ppm: 15_000,
                    saturation: 200_000,
                }));
                let mut hw = Sensors::default();
                for route in [good, failed] {
                    demand.set_policy(&mut hw, route, PowerLine::Auto).unwrap();
                    demand.set_streaming(&mut hw, route, true).unwrap();
                }
                for n in 1..=10 {
                    assert_eq!(demand.ingest(&scan(n, hz)), n == 10);
                }
                hw.reject = Some(failed);
                demand.apply_pending(&mut hw, good).unwrap();
                assert!(demand.apply_pending(&mut hw, failed).is_err());
                let previous = hw.writes;
                demand.discontinuity();
                hw.reject = None;
                for n in 1..10 {
                    assert!(!demand.ingest(&scan(n, next)));
                    for route in [failed, good] {
                        demand.apply_pending(&mut hw, route).unwrap();
                        demand.set_policy(&mut hw, route, PowerLine::Auto).unwrap();
                    }
                    assert_eq!(hw.writes, previous);
                    assert_eq!(demand.applied_frequency(good), Some(first));
                    assert_eq!(demand.applied_frequency(failed), None);
                }
                assert!(demand.ingest(&scan(10, next)));
                for route in [failed, good] {
                    demand.apply_pending(&mut hw, route).unwrap();
                    assert_eq!(demand.applied_frequency(route), Some(expected));
                    demand.set_streaming(&mut hw, route, false).unwrap();
                }
                assert!(!hw.active);
            }
        }
    }
}

#[test]
fn failed_update_expires_after_sample_gap() {
    for (good, failed) in [(Front, Rear), (Rear, Front)] {
        for (hz, first, alternate) in [(100, Frequency::Hz50, 120), (120, Frequency::Hz60, 100)] {
            for gap in [MAX_GAP_NS - 1, MAX_GAP_NS, MAX_GAP_NS + 1] {
                let mut demand = CameraDemand::new(Some(Calibration {
                    sample_rate_millihz: 1_200_000,
                    minimum_modulation_ppm: 15_000,
                    saturation: 200_000,
                }));
                let mut hw = Sensors::default();
                for route in [good, failed] {
                    demand.set_policy(&mut hw, route, PowerLine::Auto).unwrap();
                    demand.set_streaming(&mut hw, route, true).unwrap();
                }
                for n in 1..=10 {
                    assert_eq!(demand.ingest(&scan(n, hz)), n == 10);
                }
                hw.reject = Some(failed);
                demand.apply_pending(&mut hw, good).unwrap();
                assert!(demand.apply_pending(&mut hw, failed).is_err());
                let writes = hw.writes;
                hw.reject = None;
                let expired = gap > MAX_GAP_NS;
                for n in 0..10 {
                    let mut packet = scan(11 + n, alternate);
                    let arrival = 500_000_000 + gap + n * 50_000_000;
                    packet[536..544].copy_from_slice(&arrival.to_le_bytes());
                    assert_eq!(demand.ingest(&packet), n == 9);
                    for route in [failed, good] {
                        demand.apply_pending(&mut hw, route).unwrap();
                        demand.set_policy(&mut hw, route, PowerLine::Auto).unwrap();
                    }
                    if n < 9 {
                        assert_eq!(demand.applied_frequency(good), Some(first));
                        assert_eq!(
                            demand.applied_frequency(failed),
                            (!expired).then_some(first)
                        );
                        assert_eq!(hw.writes[good as usize], writes[good as usize]);
                        assert_eq!(
                            hw.writes[failed as usize],
                            writes[failed as usize] + usize::from(!expired)
                        );
                    }
                }
                for route in [good, failed] {
                    let expected = if alternate == 120 {
                        Frequency::Hz60
                    } else {
                        Frequency::Hz50
                    };
                    assert_eq!(demand.applied_frequency(route), Some(expected));
                    demand.set_streaming(&mut hw, route, false).unwrap();
                }
                assert!(!hw.active);
            }
        }
    }
}
