//! A tuner for tests, in place of `/dev/radio0`: a band with stations on
//! it, a hardware seek between them, and RDS as the driver reads it out.
//! For fm-core's tests, and the app's, with the `fake` feature.

use std::io;
use std::sync::{Arc, Mutex};

use crate::region::Region;
use crate::tuner::{Opener, Tuner};
use crate::v4l2::{self, RadioIo, SeekRequest, TunerInfo, Units};

/// What is on the air and what the tuner was told, in 62.5 Hz units
#[derive(Default)]
pub struct Air {
    pub stations: Vec<u32>,
    pub at: u32,
    pub muted: Option<bool>,
    pub volume: Option<i32>,
    pub deemphasis: Option<i32>,
    /// RDS waiting to be read, three bytes a block
    pub rds: Vec<u8>,
    pub opens: u32,
    /// The device is someone else's
    pub fail_open: bool,
}

pub struct FakeRadio(pub Arc<Mutex<Air>>);

impl RadioIo for FakeRadio {
    fn capabilities(&mut self) -> io::Result<u32> {
        Ok(v4l2::CAP_TUNER | v4l2::CAP_RADIO | v4l2::CAP_RDS_CAPTURE)
    }

    fn tuner(&mut self) -> io::Result<TunerInfo> {
        let air = self.0.lock().unwrap();
        let on = air.stations.contains(&air.at);
        Ok(TunerInfo {
            capability: 1,
            rxsubchans: if on { 2 } else { 1 },
            signal: if on { 65535 / 2 } else { 0 },
            ..Default::default()
        })
    }

    fn frequency(&mut self) -> io::Result<u32> {
        Ok(self.0.lock().unwrap().at)
    }

    fn set_frequency(&mut self, units: u32) -> io::Result<()> {
        self.0.lock().unwrap().at = units;
        Ok(())
    }

    /// As the driver: a spacing other than 50, 100 or 200 kHz is refused,
    /// 0 keeping the step there is (fmdrv_v4l2.c, its S_HW_FREQ_SEEK)
    fn hw_seek(&mut self, r: &SeekRequest) -> io::Result<()> {
        if ![0, 50_000, 100_000, 200_000].contains(&r.spacing_hz) {
            return Err(io::Error::from_raw_os_error(libc::EINVAL));
        }
        let mut air = self.0.lock().unwrap();
        let mut s: Vec<u32> = air.stations.iter().copied().filter(|&f| f >= r.low && f <= r.high).collect();
        s.sort();
        let at = air.at;
        let next = if r.upward {
            s.iter().find(|&&f| f > at).or(if r.wrap { s.first() } else { None })
        } else {
            s.iter().rev().find(|&&f| f < at).or(if r.wrap { s.last() } else { None })
        };
        match next {
            Some(&f) => {
                air.at = f;
                Ok(())
            }
            None => Err(io::Error::from_raw_os_error(libc::ENODATA)),
        }
    }

    fn set_control(&mut self, id: u32, value: i32) -> io::Result<()> {
        let mut air = self.0.lock().unwrap();
        match id {
            v4l2::CID_AUDIO_MUTE => air.muted = Some(value != 0),
            v4l2::CID_AUDIO_VOLUME => air.volume = Some(value),
            v4l2::CID_TUNE_DEEMPHASIS => air.deemphasis = Some(value),
            _ => return Err(io::Error::from_raw_os_error(libc::EINVAL)),
        }
        Ok(())
    }

    fn read_rds(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        let mut air = self.0.lock().unwrap();
        let n = air.rds.len().min(buf.len());
        buf[..n].copy_from_slice(&air.rds[..n]);
        air.rds.drain(..n);
        Ok(n)
    }
}

/// kHz in the fake tuner's units
pub fn units(khz: u32) -> u32 {
    Units::LOW.from_khz(khz)
}

/// The air with stations on these frequencies, kHz, and what opens a
/// tuner on it, as [`Tuner::system`] opens `/dev/radio0`
pub fn air(stations: &[u32]) -> (Opener, Arc<Mutex<Air>>) {
    let air = Arc::new(Mutex::new(Air {
        stations: stations.iter().map(|&f| units(f)).collect(),
        ..Default::default()
    }));
    let a = air.clone();
    let opener: Opener = Box::new(move || {
        let mut x = a.lock().unwrap();
        if x.fail_open {
            return Err(io::Error::from_raw_os_error(libc::EBUSY));
        }
        x.opens += 1;
        Ok(Box::new(FakeRadio(a.clone())) as Box<dyn RadioIo>)
    });
    (opener, air)
}

/// A tuner on the World band, on the air with these stations, kHz
pub fn tuner_on(stations: &[u32]) -> (Tuner, Arc<Mutex<Air>>) {
    let (opener, air) = air(stations);
    (Tuner::new(opener, Region::World.band()), air)
}

/// A group as the driver reads it out: blocks A..D, [lsb, msb, number |
/// 0x40 if the chip corrected it]
pub fn group(a: u16, b: u16, c: u16, d: u16, corrected: u8) -> Vec<u8> {
    let mut out = Vec::new();
    for (n, w) in [a, b, c, d].into_iter().enumerate() {
        let flag = if corrected & (1 << n) != 0 { 0x40 } else { 0 };
        out.extend_from_slice(&[w as u8, (w >> 8) as u8, n as u8 | flag]);
    }
    out
}

/// Block B of a group of a type (0..15), version B or not, with its low
/// 5 bits
pub fn block_b(kind: u16, version_b: bool, low: u16) -> u16 {
    kind << 12 | u16::from(version_b) << 11 | low
}

/// The four 0A groups of a station's name, with its identity
pub fn ps_groups(pi: u16, name: &[u8; 8]) -> Vec<u8> {
    let mut out = Vec::new();
    for seg in 0..4u16 {
        let d = u16::from(name[seg as usize * 2]) << 8 | u16::from(name[seg as usize * 2 + 1]);
        out.extend(group(pi, block_b(0, false, seg), 0xe0cd, d, 0));
    }
    out
}

/// The 2A groups of a radio text, A/B flag ab
pub fn rt_groups(pi: u16, ab: u16, text: &[u8], corrected: u8) -> Vec<u8> {
    let mut out = Vec::new();
    for (seg, chunk) in text.chunks(4).enumerate() {
        let mut b = [b' '; 4];
        b[..chunk.len()].copy_from_slice(chunk);
        let c = u16::from(b[0]) << 8 | u16::from(b[1]);
        let d = u16::from(b[2]) << 8 | u16::from(b[3]);
        out.extend(group(pi, block_b(2, false, ab << 4 | seg as u16), c, d, corrected));
    }
    out
}
