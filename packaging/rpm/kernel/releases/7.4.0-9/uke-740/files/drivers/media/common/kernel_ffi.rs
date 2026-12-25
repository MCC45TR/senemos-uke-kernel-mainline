// SPDX-License-Identifier: GPL-2.0-only

use crate::camera_demand::{Camera, CameraDemand, ChangeError, Device, PowerLine};
use crate::{Calibration, Frequency, SCAN_SIZE};
use core::ffi::{c_int, c_void};
use core::mem::{align_of, size_of};

const EINVAL: c_int = -22;
const EOPNOTSUPP: c_int = -95;

#[repr(C)]
struct FlickerOps {
    context: *mut c_void,
    start: Option<unsafe extern "C" fn(*mut c_void) -> c_int>,
    stop: Option<unsafe extern "C" fn(*mut c_void)>,
    shutter: Option<unsafe extern "C" fn(*mut c_void, u32, u32) -> c_int>,
}

struct KernelDevice {
    context: *mut c_void,
    start: unsafe extern "C" fn(*mut c_void) -> c_int,
    stop: unsafe extern "C" fn(*mut c_void),
    shutter: unsafe extern "C" fn(*mut c_void, u32, u32) -> c_int,
}

impl Device for KernelDevice {
    type Error = c_int;

    fn start_samples(&mut self) -> Result<(), Self::Error> {
        // The caller keeps the callbacks and their context live and serialized.
        callback_result(unsafe { (self.start)(self.context) })
    }

    fn stop_samples(&mut self) {
        // The caller keeps the callbacks and their context live and serialized.
        unsafe { (self.stop)(self.context) };
    }

    fn set_shutter_frequency(
        &mut self,
        camera: Camera,
        value: Option<Frequency>,
    ) -> Result<(), Self::Error> {
        let optical_hertz = match value {
            None => 0,
            Some(Frequency::Hz50) => 100,
            Some(Frequency::Hz60) => 120,
        };
        // Only this camera's existing shutter setter may run here.
        callback_result(unsafe { (self.shutter)(self.context, camera as u32, optical_hertz) })
    }
}

fn callback_result(status: c_int) -> Result<(), c_int> {
    match status {
        0 => Ok(()),
        ..=-1 => Err(status),
        _ => Err(EINVAL),
    }
}

fn change_result(result: Result<(), ChangeError<c_int>>) -> c_int {
    match result {
        Ok(()) => 0,
        Err(ChangeError::Device(status)) => status,
        Err(ChangeError::AutoUnavailable) => EOPNOTSUPP,
    }
}

fn parse_camera(route: u32) -> Option<Camera> {
    match route {
        0 => Some(Camera::Front),
        1 => Some(Camera::Rear),
        _ => None,
    }
}

fn parse_policy(mode: u32) -> Option<PowerLine> {
    match mode {
        0 => Some(PowerLine::Off),
        1 => Some(PowerLine::Hz50),
        2 => Some(PowerLine::Hz60),
        3 => Some(PowerLine::Auto),
        _ => None,
    }
}

fn aligned_state(state: *mut c_void) -> bool {
    !state.is_null() && state.addr() % align_of::<CameraDemand>() == 0
}

#[no_mangle]
extern "C" fn uke_flicker_state_size() -> usize {
    size_of::<CameraDemand>()
}

#[no_mangle]
extern "C" fn uke_flicker_state_align() -> usize {
    align_of::<CameraDemand>()
}

// The caller owns this aligned storage and initializes it once before use.
#[no_mangle]
unsafe extern "C" fn uke_flicker_init(
    state: *mut c_void,
    bytes: usize,
    rate_millihz: u32,
    minimum_modulation_ppm: u32,
    saturation: i32,
) -> c_int {
    if !aligned_state(state) || bytes < size_of::<CameraDemand>() {
        return EINVAL;
    }
    let demand = CameraDemand::new(Some(Calibration {
        sample_rate_millihz: rate_millihz,
        minimum_modulation_ppm,
        saturation,
    }));
    let supports_auto = c_int::from(demand.has_auto());
    // The caller supplied an aligned region large enough for this value.
    unsafe { state.cast::<CameraDemand>().write(demand) };
    supports_auto
}

// The C caller must serialize operations on initialized storage. Callbacks
// must not reenter this state and must be valid for the duration of the call.
unsafe fn with_device(
    state: *mut c_void,
    ops: *const FlickerOps,
    route: u32,
    apply: impl FnOnce(&mut CameraDemand, &mut KernelDevice, Camera) -> c_int,
) -> c_int {
    let Some(camera) = parse_camera(route) else {
        return EINVAL;
    };
    if !aligned_state(state) || ops.is_null() {
        return EINVAL;
    }
    // The caller keeps ops live and initialized through the callbacks.
    let ops = unsafe { &*ops };
    let (Some(start), Some(stop), Some(shutter)) = (ops.start, ops.stop, ops.shutter) else {
        return EINVAL;
    };
    let mut device = KernelDevice {
        context: ops.context,
        start,
        stop,
        shutter,
    };
    // Initialized storage is exclusively held by the caller's driver lock.
    let state = unsafe { &mut *state.cast::<CameraDemand>() };
    apply(state, &mut device, camera)
}

#[no_mangle]
unsafe extern "C" fn uke_flicker_policy(
    state: *mut c_void,
    ops: *const FlickerOps,
    route: u32,
    mode: u32,
) -> c_int {
    let Some(mode) = parse_policy(mode) else {
        return EINVAL;
    };
    unsafe {
        with_device(state, ops, route, |state, device, camera| {
            change_result(state.set_policy(device, camera, mode))
        })
    }
}

#[no_mangle]
unsafe extern "C" fn uke_flicker_stream(
    state: *mut c_void,
    ops: *const FlickerOps,
    route: u32,
    active: u32,
) -> c_int {
    if active > 1 {
        return EINVAL;
    }
    unsafe {
        with_device(state, ops, route, |state, device, camera| {
            change_result(state.set_streaming(device, camera, active == 1))
        })
    }
}

#[no_mangle]
unsafe extern "C" fn uke_flicker_ingest(
    state: *mut c_void,
    scan: *const u8,
    bytes: usize,
) -> c_int {
    if !aligned_state(state) || scan.is_null() || bytes != SCAN_SIZE {
        return EINVAL;
    }
    // Both regions are initialized, live and disjoint for the duration of this call.
    let (state, scan) = unsafe {
        (
            &mut *state.cast::<CameraDemand>(),
            &*scan.cast::<[u8; SCAN_SIZE]>(),
        )
    };
    c_int::from(state.ingest(scan))
}

#[no_mangle]
unsafe extern "C" fn uke_flicker_expire(state: *mut c_void, now_ns: u64) -> c_int {
    if !aligned_state(state) {
        return EINVAL;
    }
    // SAFETY: The caller owns the initialized state under the controller mutex.
    unsafe { &mut *state.cast::<CameraDemand>() }.expire(now_ns);
    0
}

#[no_mangle]
unsafe extern "C" fn uke_flicker_discontinuity(state: *mut c_void) -> c_int {
    if !aligned_state(state) {
        return EINVAL;
    }
    // The consumer serializes this reset with packet processing and policy changes.
    unsafe { &mut *state.cast::<CameraDemand>() }.discontinuity();
    0
}

#[no_mangle]
unsafe extern "C" fn uke_flicker_apply(
    state: *mut c_void,
    ops: *const FlickerOps,
    route: u32,
) -> c_int {
    unsafe {
        with_device(state, ops, route, |state, device, camera| {
            state.apply_pending(device, camera).err().unwrap_or(0)
        })
    }
}
