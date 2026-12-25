// SPDX-License-Identifier: GPL-2.0-only
//! Read-only Cliffs low-power monitor for Xiaomi Uke.

use core::fmt;

// Cliffs indices from MiCode Xiaomi_Kernel_OpenSource 5712080a,
// drivers/soc/qcom/sys_pm_vx.c. DDR uses the CXPC client order.
const CXPC: &[&str] = &[
    "TZ",
    "L3",
    "HLOS",
    "HYP",
    "SECPROC",
    "AUDIO",
    "AOP",
    "DEBUG",
    "GPU",
    "DISPLAY",
    "COMPUTE_DSP",
    "TME_HW",
    "TME_SW",
    "MDM_SW",
    "MDM_HW",
    "MDM_Q6_CESTA",
    "WLAN_RF",
    "WLAN_BB",
    "CAM_IFE0_CESTA",
    "CAM_IFE1",
    "CAM_IFE2",
    "PCI0_CESTA",
    "PCI1_CESTA",
    "WPSS",
    "DDR_AUX",
    "ARC_CPRF",
];
const AOSS: &[&str] = &[
    "APPS", "SP", "AUDIO", "AOP", "DEBUG", "GPU", "DISPLAY", "COMPUTE", "TME", "MODEM", "WLAN_RF",
    "WLAN_BB", "CAM", "PCIE", "WPSS",
];

const SIZE: usize = 1024;
const WORDS: usize = SIZE / 4;

#[derive(Debug, PartialEq)]
enum Fault {
    Empty,
    Unsupported,
    Invalid,
    Unstable,
    Read,
}

struct Log<'a> {
    mode: &'static str,
    clients: &'static [&'static str],
    shift: u32,
    duration: u32,
    flush: u32,
    stride: usize,
    capacity: usize,
    rows: &'a [u32],
}

fn snapshot<'a>(
    words: &'a mut [u32],
    mut read: impl FnMut(usize) -> Option<u32>,
) -> core::result::Result<Log<'a>, Fault> {
    if words.len() != WORDS {
        return Err(Fault::Invalid);
    }
    for _ in 0..3 {
        let header = read(0).ok_or(Fault::Read)?;
        if header == 0 {
            return Err(Fault::Empty);
        }
        let (mode, clients) = match header & 255 {
            0xaa => ("AOSS", AOSS),
            0xcc => ("CXPC", CXPC),
            0xdd => ("DDR", CXPC),
            _ => return Err(Fault::Unsupported),
        };
        let capacity = ((header >> 8) & 255) as usize;
        let stride = 1 + clients.len().div_ceil(4);
        if capacity == 0 || capacity > (WORDS - 2) / stride {
            return Err(Fault::Invalid);
        }
        let flags = read(1).ok_or(Fault::Read)?;
        let shift = (flags >> 16) & 255;
        if flags == 0 || shift >= 32 {
            return Err(Fault::Invalid);
        }
        words[0] = header;
        words[1] = flags;
        let mut end = 2;
        let mut used = 2;
        for _ in 0..capacity {
            let tick = read(end).ok_or(Fault::Read)?;
            words[end] = tick;
            used = end + 1;
            if tick == 0 {
                break;
            }
            for index in 1..stride {
                words[end + index] = read(end + index).ok_or(Fault::Read)?;
            }
            end += stride;
            used = end;
        }
        // Compare the full prefix, including any zero terminator. Firmware can
        // replace rows without changing its mode or advertised capacity.
        if !words[..used]
            .iter()
            .enumerate()
            .all(|(i, w)| read(i) == Some(*w))
        {
            continue;
        }
        if end == 2 {
            return Err(Fault::Empty);
        }
        return Ok(Log {
            mode,
            clients,
            shift,
            duration: flags & 65535,
            flush: flags >> 24,
            stride,
            capacity,
            rows: &words[2..end],
        });
    }
    Err(Fault::Unstable)
}

impl fmt::Display for Log<'_> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        writeln!(
            f,
            "mode={} duration_ms={} shift={} flush={} rows={} capacity={}",
            self.mode,
            self.duration,
            self.shift,
            self.flush,
            self.rows.len() / self.stride,
            self.capacity
        )?;
        let mut common = (1u32 << self.clients.len()) - 1;
        let mut last = 0;
        for row in self.rows.chunks_exact(self.stride) {
            last = 0;
            write!(f, "tick={} tick32={}", row[0], row[0] << self.shift)?;
            for (index, name) in self.clients.iter().enumerate() {
                let value = (row[1 + index / 4] >> (8 * (index % 4))) & 255;
                if value != 0 {
                    write!(f, " {name}={value}")?;
                    last |= 1 << index;
                }
            }
            if last == 0 {
                write!(f, " zero")?;
            }
            writeln!(f)?;
            common &= last;
        }
        for (label, mask) in [("last", last), ("continuous", common)] {
            write!(f, "{label}")?;
            for (index, name) in self.clients.iter().enumerate() {
                if mask & (1 << index) != 0 {
                    write!(f, " {name}")?;
                }
            }
            writeln!(f)?;
        }
        Ok(())
    }
}

#[cfg(not(test))]
use kernel::{
    bindings,
    debugfs::{Dir, File},
    device::Core,
    io::{mem::DevresExclusiveIoMem, Io},
    of, platform,
    prelude::*,
};

#[cfg(not(test))]
kernel::module_platform_driver! {
    type: Monitor,
    name: "uke_pm_vx",
    authors: ["Uke Linux"],
    description: "Xiaomi Uke Cliffs power collapse monitor log",
    license: "GPL",
}

#[cfg(not(test))]
kernel::of_device_table!(
    OF_TABLE,
    <Monitor as platform::Driver>::IdInfo,
    [(of::DeviceId::new(c"qcom,sys-pm-cliffs"), ())]
);

#[cfg(not(test))]
#[pin_data]
struct Monitor {
    #[pin]
    _log: File<DevresExclusiveIoMem<SIZE>>,
    _dir: Dir,
}

#[cfg(not(test))]
fn show_log(mem: &DevresExclusiveIoMem<SIZE>, f: &mut fmt::Formatter<'_>) -> fmt::Result {
    let Ok(mut words) = kernel::kvec!(0u32; WORDS) else {
        return writeln!(f, "unavailable=memory");
    };
    let Some(sample) =
        mem.try_access_with(|io| snapshot(&mut words, |index| io.try_read32(index * 4).ok()))
    else {
        return writeln!(f, "unavailable=removed");
    };
    match sample {
        Ok(log) => write!(f, "{log}"),
        Err(err) => writeln!(f, "unavailable={err:?}"),
    }
}

#[cfg(not(test))]
fn map_log(pdev: &platform::Device<Core<'_>>) -> Result<DevresExclusiveIoMem<SIZE>> {
    // SAFETY: The boot OF root is permanent. These two queries use static
    // NUL-terminated strings and do not retain the pointer.
    let fitted = unsafe {
        let root = bindings::of_root;
        !root.is_null()
            && bindings::of_device_is_compatible(root, c"xiaomi,uke".as_ptr()) != 0
            && bindings::of_device_is_compatible(root, c"qcom,sm7675".as_ptr()) != 0
    };
    let node = pdev.as_ref().fwnode().ok_or(ENODEV)?;
    let region = pdev.resource_by_index(0).ok_or(ENODEV)?;
    if !fitted
        || !node.is_of_node()
        || node.property_match_string(c"compatible", c"qcom,sys-pm-violators") != Ok(0)
        || node.property_match_string(c"compatible", c"qcom,sys-pm-cliffs") != Ok(1)
        || region.start() != 0x0c32_0000
        || region.size() != (SIZE as u64).into()
        || pdev.resource_by_index(1).is_some()
    {
        return Err(ENODEV);
    }
    pdev.io_request_by_index(0)
        .ok_or(ENODEV)?
        .iomap_exclusive_sized::<SIZE>()?
        .into_devres()
}

#[cfg(not(test))]
impl platform::Driver for Monitor {
    type IdInfo = ();
    type Data<'bound> = Self;
    const OF_ID_TABLE: Option<of::IdTable<Self::IdInfo>> = Some(&OF_TABLE);

    fn probe<'bound>(
        pdev: &'bound platform::Device<Core<'_>>,
        _: Option<&'bound Self::IdInfo>,
    ) -> impl PinInit<Self, Error> + 'bound {
        let mem = map_log(pdev);
        let dir = Dir::new(c"sys_pm_vx");
        try_pin_init! {
            Self {
                _log <- dir.read_callback_file(c"sys_pm_violators", mem?, &show_log),
                _dir: dir,
            }
        }
    }
}
