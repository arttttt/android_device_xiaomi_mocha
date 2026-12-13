//! The tuner as V4L2 has a radio: `/dev/radio0`, its ioctls, and RDS read
//! out of it as raw blocks.
//!
//! The Broadcom driver (drivers/bluetooth/broadcom/v4l2_fm_driver) lets the
//! device be opened once, tunes in 62.5 Hz units (`V4L2_TUNER_CAP_LOW`),
//! seeks by itself (`VIDIOC_S_HW_FREQ_SEEK`, within the range asked, in steps
//! of 50, 100 or 200 kHz), and gives RDS through `read()`: three bytes a
//! block, LSB, MSB, and the block's number and flags. It has no
//! `V4L2_CID_RDS_RECEPTION`; RDS is always on.

use std::fs::{File, OpenOptions};
use std::io::{self, Read};
use std::os::fd::AsRawFd;
use std::os::unix::fs::OpenOptionsExt;
use std::path::Path;

/// Where the driver puts the radio
pub const DEVICE: &str = "/dev/radio0";

pub const CAP_RDS_CAPTURE: u32 = 0x0000_0100;
pub const CAP_TUNER: u32 = 0x0001_0000;
pub const CAP_RADIO: u32 = 0x0004_0000;

const TUNER_CAP_LOW: u32 = 0x0001;
const TUNER_SUB_STEREO: u32 = 0x0002;
const TUNER_RADIO: u32 = 1;

pub const CID_AUDIO_VOLUME: u32 = 0x0098_0905;
pub const CID_AUDIO_MUTE: u32 = 0x0098_0909;
pub const CID_TUNE_DEEMPHASIS: u32 = 0x00a1_0901;
pub const DEEMPHASIS_50_US: i32 = 1;
pub const DEEMPHASIS_75_US: i32 = 2;

const IOC_WRITE: u32 = 1;
const IOC_READ: u32 = 2;

const fn ioc(dir: u32, nr: u32, size: usize) -> u32 {
    (dir << 30) | ((size as u32) << 16) | ((b'V' as u32) << 8) | nr
}

#[repr(C)]
struct Capability {
    driver: [u8; 16],
    card: [u8; 32],
    bus_info: [u8; 32],
    version: u32,
    capabilities: u32,
    device_caps: u32,
    reserved: [u32; 3],
}

#[repr(C)]
struct Tuner {
    index: u32,
    name: [u8; 32],
    kind: u32,
    capability: u32,
    rangelow: u32,
    rangehigh: u32,
    rxsubchans: u32,
    audmode: u32,
    signal: i32,
    afc: i32,
    reserved: [u32; 4],
}

#[repr(C)]
struct Frequency {
    tuner: u32,
    kind: u32,
    frequency: u32,
    reserved: [u32; 8],
}

#[repr(C)]
struct HwFreqSeek {
    tuner: u32,
    kind: u32,
    seek_upward: u32,
    wrap_around: u32,
    spacing: u32,
    rangelow: u32,
    rangehigh: u32,
    reserved: [u32; 5],
}

#[repr(C)]
struct Control {
    id: u32,
    value: i32,
}

const VIDIOC_QUERYCAP: u32 = ioc(IOC_READ, 0, size_of::<Capability>());
const VIDIOC_S_CTRL: u32 = ioc(IOC_READ | IOC_WRITE, 28, size_of::<Control>());
const VIDIOC_G_TUNER: u32 = ioc(IOC_READ | IOC_WRITE, 29, size_of::<Tuner>());
const VIDIOC_G_FREQUENCY: u32 = ioc(IOC_READ | IOC_WRITE, 56, size_of::<Frequency>());
const VIDIOC_S_FREQUENCY: u32 = ioc(IOC_WRITE, 57, size_of::<Frequency>());
const VIDIOC_S_HW_FREQ_SEEK: u32 = ioc(IOC_WRITE, 82, size_of::<HwFreqSeek>());

/// How a driver counts frequencies: 62.5 Hz units for a tuner with
/// `V4L2_TUNER_CAP_LOW`, 62.5 kHz units for one without
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Units {
    per_mhz: u64,
}

impl Units {
    pub const LOW: Units = Units { per_mhz: 16_000 };
    pub const HIGH: Units = Units { per_mhz: 16 };

    pub fn from_khz(self, khz: u32) -> u32 {
        ((u64::from(khz) * self.per_mhz + 500) / 1000) as u32
    }

    pub fn to_khz(self, units: u32) -> u32 {
        ((u64::from(units) * 1000 + self.per_mhz / 2) / self.per_mhz) as u32
    }
}

/// What `VIDIOC_G_TUNER` says of the tuner
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct TunerInfo {
    pub capability: u32,
    pub rangelow: u32,
    pub rangehigh: u32,
    pub rxsubchans: u32,
    /// 0..65535
    pub signal: i32,
}

impl TunerInfo {
    pub fn units(&self) -> Units {
        if self.capability & TUNER_CAP_LOW != 0 {
            Units::LOW
        } else {
            Units::HIGH
        }
    }

    /// Stereo being received, as the spec has it: rxsubchans, not audmode
    pub fn stereo(&self) -> bool {
        self.rxsubchans & TUNER_SUB_STEREO != 0
    }

    pub fn signal_percent(&self) -> u8 {
        (self.signal.clamp(0, 65535) * 100 / 65535) as u8
    }
}

/// A seek done by the tuner itself, in the driver's units
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SeekRequest {
    pub upward: bool,
    pub wrap: bool,
    pub spacing_hz: u32,
    pub low: u32,
    pub high: u32,
}

/// A radio tuner, as the rest of the app sees one: the V4L2 device, or a
/// stand-in for it in tests
pub trait RadioIo: Send {
    /// `V4L2_CAP_*`
    fn capabilities(&mut self) -> io::Result<u32>;
    fn tuner(&mut self) -> io::Result<TunerInfo>;
    /// In the driver's units
    fn frequency(&mut self) -> io::Result<u32>;
    fn set_frequency(&mut self, units: u32) -> io::Result<()>;
    /// Returns once the tuner is on a station; `ENODATA` if there is none
    fn hw_seek(&mut self, request: &SeekRequest) -> io::Result<()>;
    fn set_control(&mut self, id: u32, value: i32) -> io::Result<()>;
    /// The RDS blocks waiting, three bytes each; 0 when there are none
    fn read_rds(&mut self, buf: &mut [u8]) -> io::Result<usize>;
}

/// The V4L2 radio device, held open: the driver takes one opener
pub struct V4l2Radio {
    file: File,
}

impl V4l2Radio {
    /// Opened not to block: RDS is read only when there is some
    pub fn open(path: &Path) -> io::Result<Self> {
        let file = OpenOptions::new()
            .read(true)
            .custom_flags(libc::O_NONBLOCK | libc::O_CLOEXEC)
            .open(path)?;
        Ok(V4l2Radio { file })
    }

    fn ioctl<T>(&self, request: u32, arg: &mut T) -> io::Result<()> {
        loop {
            // SAFETY: arg is the struct the request's size and number name
            let ret = unsafe {
                libc::ioctl(self.file.as_raw_fd(), request as _, arg as *mut T)
            };
            if ret >= 0 {
                return Ok(());
            }
            let err = io::Error::last_os_error();
            if err.kind() != io::ErrorKind::Interrupted {
                return Err(err);
            }
        }
    }
}

/// A V4L2 struct, zeroed: all of them are plain integers and bytes
fn zeroed<T>() -> T {
    // SAFETY: only used on the repr(C) integer structs above
    unsafe { std::mem::zeroed() }
}

impl RadioIo for V4l2Radio {
    fn capabilities(&mut self) -> io::Result<u32> {
        let mut cap: Capability = zeroed();
        self.ioctl(VIDIOC_QUERYCAP, &mut cap)?;
        Ok(cap.capabilities)
    }

    fn tuner(&mut self) -> io::Result<TunerInfo> {
        let mut t: Tuner = zeroed();
        self.ioctl(VIDIOC_G_TUNER, &mut t)?;
        Ok(TunerInfo {
            capability: t.capability,
            rangelow: t.rangelow,
            rangehigh: t.rangehigh,
            rxsubchans: t.rxsubchans,
            signal: t.signal,
        })
    }

    fn frequency(&mut self) -> io::Result<u32> {
        let mut f: Frequency = zeroed();
        f.kind = TUNER_RADIO;
        self.ioctl(VIDIOC_G_FREQUENCY, &mut f)?;
        Ok(f.frequency)
    }

    fn set_frequency(&mut self, units: u32) -> io::Result<()> {
        let mut f: Frequency = zeroed();
        f.kind = TUNER_RADIO;
        f.frequency = units;
        self.ioctl(VIDIOC_S_FREQUENCY, &mut f)
    }

    fn hw_seek(&mut self, request: &SeekRequest) -> io::Result<()> {
        let mut s: HwFreqSeek = zeroed();
        s.kind = TUNER_RADIO;
        s.seek_upward = request.upward.into();
        s.wrap_around = request.wrap.into();
        s.spacing = request.spacing_hz;
        s.rangelow = request.low;
        s.rangehigh = request.high;
        self.ioctl(VIDIOC_S_HW_FREQ_SEEK, &mut s)
    }

    fn set_control(&mut self, id: u32, value: i32) -> io::Result<()> {
        let mut c = Control { id, value };
        self.ioctl(VIDIOC_S_CTRL, &mut c)
    }

    fn read_rds(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        loop {
            match self.file.read(buf) {
                Ok(n) => return Ok(n),
                Err(e) if e.kind() == io::ErrorKind::WouldBlock => return Ok(0),
                Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                Err(e) => return Err(e),
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// As include/uapi/linux/v4l2-controls.h and videodev2.h build them: the
    /// fake tuner takes these same numbers, so only this sees a slip
    #[test]
    fn controls_and_capabilities_are_the_kernels() {
        let user_base = 0x0098_0000 | 0x900;
        let fm_rx_base = 0x00a1_0000 | 0x900;
        assert_eq!(CID_AUDIO_VOLUME, user_base + 5);
        assert_eq!(CID_AUDIO_MUTE, user_base + 9);
        assert_eq!(CID_TUNE_DEEMPHASIS, fm_rx_base + 1);
        // V4L2_PREEMPHASIS_50_uS, _75_uS, after _DISABLED
        assert_eq!((DEEMPHASIS_50_US, DEEMPHASIS_75_US), (1, 2));
        assert_eq!((CAP_RDS_CAPTURE, CAP_TUNER, CAP_RADIO), (0x100, 0x1_0000, 0x4_0000));
    }

    #[test]
    fn structs_have_the_kernels_sizes() {
        assert_eq!(size_of::<Capability>(), 104);
        assert_eq!(size_of::<Tuner>(), 84);
        assert_eq!(size_of::<Frequency>(), 44);
        assert_eq!(size_of::<HwFreqSeek>(), 48);
        assert_eq!(size_of::<Control>(), 8);
    }

    #[test]
    fn requests_are_the_kernels() {
        // as <linux/videodev2.h> makes them
        assert_eq!(VIDIOC_QUERYCAP, 0x8068_5600);
        assert_eq!(VIDIOC_S_CTRL, 0xc008_561c);
        assert_eq!(VIDIOC_G_TUNER, 0xc054_561d);
        assert_eq!(VIDIOC_G_FREQUENCY, 0xc02c_5638);
        assert_eq!(VIDIOC_S_FREQUENCY, 0x402c_5639);
        assert_eq!(VIDIOC_S_HW_FREQ_SEEK, 0x4030_5652);
    }

    #[test]
    fn units_both_ways() {
        assert_eq!(Units::LOW.from_khz(102_000), 1_632_000);
        assert_eq!(Units::LOW.to_khz(1_632_000), 102_000);
        assert_eq!(Units::LOW.to_khz(Units::LOW.from_khz(87_550)), 87_550);
        assert_eq!(Units::HIGH.from_khz(100_000), 1_600);
        assert_eq!(Units::HIGH.to_khz(1_600), 100_000);
    }

    #[test]
    fn tuner_info() {
        let t = TunerInfo { capability: 1, rxsubchans: 2, signal: 65535, ..Default::default() };
        assert_eq!(t.units(), Units::LOW);
        assert!(t.stereo());
        assert_eq!(t.signal_percent(), 100);
        let t = TunerInfo { signal: -5, ..Default::default() };
        assert_eq!(t.units(), Units::HIGH);
        assert!(!t.stereo());
        assert_eq!(t.signal_percent(), 0);
    }
}
