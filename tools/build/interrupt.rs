// SPDX-License-Identifier: MIT
use std::io;
use std::sync::atomic::{AtomicI32, Ordering};

static INTERRUPTED: AtomicI32 = AtomicI32::new(0);

unsafe extern "C" {
    fn signal(number: i32, handler: extern "C" fn(i32)) -> usize;
}

extern "C" fn record(number: i32) {
    let _ = INTERRUPTED.compare_exchange(0, number, Ordering::Relaxed, Ordering::Relaxed);
}

pub fn install() -> io::Result<()> {
    for number in [2, 15] {
        // SIGINT and SIGTERM only record an atomic integer in the handler.
        if unsafe { signal(number, record) } == usize::MAX {
            return Err(io::Error::last_os_error());
        }
    }
    Ok(())
}

pub fn received() -> Option<i32> {
    let signal = INTERRUPTED.load(Ordering::Relaxed);
    (signal != 0).then_some(signal)
}
