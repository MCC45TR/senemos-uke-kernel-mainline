// SPDX-License-Identifier: GPL-2.0-only

use crate::{Calibration, Detector, Frequency, SCAN_SIZE};

/// Sensor index used by the native camera callbacks.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(usize)]
pub enum Camera {
    /// Front-facing camera.
    Front,
    /// Rear-facing camera.
    Rear,
}

/// Power-line frequency policy requested through the V4L2 control.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u32)]
pub enum PowerLine {
    /// Do not constrain the exposure to a mains period.
    Off = 0,
    /// Use the 50 Hz shutter setting.
    Hz50 = 1,
    /// Use the 60 Hz shutter setting.
    Hz60 = 2,
    /// Follow the calibrated ambient waveform detector.
    Auto = 3,
}

#[derive(Clone, Copy)]
struct Stream {
    streaming: bool,
    mode: PowerLine,
}

impl Stream {
    const IDLE: Self = Self {
        streaming: false,
        mode: PowerLine::Off,
    };

    fn needs_samples(self) -> bool {
        self.streaming && self.mode == PowerLine::Auto
    }

    fn shutter_frequency(self, confirmed: Option<Frequency>) -> Option<Frequency> {
        if !self.streaming {
            return None;
        }
        match self.mode {
            PowerLine::Off => None,
            PowerLine::Hz50 => Some(Frequency::Hz50),
            PowerLine::Hz60 => Some(Frequency::Hz60),
            PowerLine::Auto => confirmed,
        }
    }
}

/// The caller serializes SSC packets, stream changes and V4L2 control operations.
/// Program the effective shutter with the sensor's existing exposure setter.
/// Stop the firmware subscription only after the final automatic stream leaves.
pub trait Device {
    /// Error returned by the sensor or waveform provider.
    type Error;

    /// Subscribe to waveform scans for the first automatic stream.
    fn start_samples(&mut self) -> Result<(), Self::Error>;
    /// Release the waveform subscription after the last automatic stream.
    fn stop_samples(&mut self);
    /// Program the sensor or clear its constraint when the frequency is None.
    fn set_shutter_frequency(
        &mut self,
        camera: Camera,
        frequency: Option<Frequency>,
    ) -> Result<(), Self::Error>;
}

/// Reason a camera policy or streaming transition could not be applied.
#[derive(Debug, Eq, PartialEq)]
pub enum ChangeError<E> {
    /// No detector with valid calibration is available.
    AutoUnavailable,
    /// A provider rejected the requested change.
    Device(E),
}

/// Coordinates two independently controlled cameras sharing one detector.
pub struct CameraDemand {
    detector: Option<Detector>,
    streams: [Stream; 2],
    applied: [Option<Frequency>; 2],
}

impl CameraDemand {
    /// Initialize both streams idle. Manual modes remain available without calibration.
    pub fn new(calibration: Option<Calibration>) -> Self {
        Self {
            detector: calibration.and_then(Detector::new),
            streams: [Stream::IDLE; 2],
            applied: [None; 2],
        }
    }

    /// Return whether calibration allowed the detector to start.
    pub fn has_auto(&self) -> bool {
        self.detector.is_some()
    }

    /// Change the requested policy and apply it immediately to an active stream.
    pub fn set_policy<D: Device>(
        &mut self,
        device: &mut D,
        camera: Camera,
        mode: PowerLine,
    ) -> Result<(), ChangeError<D::Error>> {
        if mode == PowerLine::Auto && !self.has_auto() {
            return Err(ChangeError::AutoUnavailable);
        }
        self.transition(
            device,
            camera,
            Stream {
                mode,
                ..self.streams[camera as usize]
            },
        )
    }

    /// Update streaming state and acquire or release the shared subscription as needed.
    pub fn set_streaming<D: Device>(
        &mut self,
        device: &mut D,
        camera: Camera,
        streaming: bool,
    ) -> Result<(), ChangeError<D::Error>> {
        self.transition(
            device,
            camera,
            Stream {
                streaming,
                ..self.streams[camera as usize]
            },
        )
    }

    /// Return the requested mode, including when the camera is idle.
    pub fn policy(&self, camera: Camera) -> PowerLine {
        self.streams[camera as usize].mode
    }

    /// Return the most recent effective shutter frequency tracked for this camera.
    pub fn applied_frequency(&self, camera: Camera) -> Option<Frequency> {
        self.applied[camera as usize]
    }

    /// Return true only when this packet changes the detector's selection.
    /// Run I2C updates in sleepable work, outside the SSC report critical section.
    pub fn ingest(&mut self, scan: &[u8; SCAN_SIZE]) -> bool {
        if !self.streams.iter().any(|stream| stream.needs_samples()) {
            return false;
        }
        self.detector
            .as_mut()
            .and_then(|detector| detector.ingest(scan))
            .is_some()
    }

    /// Recheck boottime before using a decision, even when SSC has gone silent.
    pub fn expire(&mut self, now_ns: u64) {
        if let Some(detector) = &mut self.detector {
            let last = detector.last_arrival;
            if now_ns < last || now_ns - last > crate::MAX_GAP_NS {
                detector.invalidate();
            }
        }
    }

    /// Reset packet continuity after an SSC restart or queue overflow.
    /// Keep the last applied setting until the new waveform is qualified.
    pub fn discontinuity(&mut self) {
        if let Some(detector) = &mut self.detector {
            // A failed shutter update must not cross an SSC epoch.
            detector.reset();
        }
    }

    /// Apply or retry a detector decision independently for either active stream.
    /// Leave the successful state intact when the other sensor returns an error.
    pub fn apply_pending<D: Device>(
        &mut self,
        device: &mut D,
        camera: Camera,
    ) -> Result<(), D::Error> {
        let slot = camera as usize;
        let stream = self.streams[slot];
        if stream.needs_samples() {
            let frequency = stream.shutter_frequency(self.confirmed());
            if frequency.is_some() && self.applied[slot] != frequency {
                device.set_shutter_frequency(camera, frequency)?;
                self.applied[slot] = frequency;
            }
        }
        Ok(())
    }

    fn confirmed(&self) -> Option<Frequency> {
        self.detector.as_ref().and_then(Detector::confirmed)
    }

    fn transition<D: Device>(
        &mut self,
        device: &mut D,
        camera: Camera,
        next: Stream,
    ) -> Result<(), ChangeError<D::Error>> {
        let slot = camera as usize;
        let old = self.streams[slot];
        let other = self.streams[1 - slot].needs_samples();
        let was_sampling = old.needs_samples() || other;
        let will_sample = next.needs_samples() || other;
        let acquired = !was_sampling && will_sample;
        if acquired {
            device.start_samples().map_err(ChangeError::Device)?;
        }

        // Repeating Auto while the detector recovers must not clear a working shutter.
        let frequency = if old.needs_samples() && next.needs_samples() {
            self.confirmed().or(self.applied[slot])
        } else {
            next.shutter_frequency(self.confirmed())
        };
        if next.streaming
            && (!old.streaming || old.mode != next.mode || self.applied[slot] != frequency)
        {
            if let Err(error) = device.set_shutter_frequency(camera, frequency) {
                if acquired {
                    device.stop_samples();
                }
                return Err(ChangeError::Device(error));
            }
        }
        self.streams[slot] = next;
        self.applied[slot] = frequency;
        if was_sampling && !will_sample {
            device.stop_samples();
            if let Some(detector) = &mut self.detector {
                detector.reset();
            }
        }
        Ok(())
    }
}
