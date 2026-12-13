//! The tuner while it is on: opened as the Android FM library starts it,
//! tuned and seeking in kHz, with RDS and the signal read as they come.
//!
//! The driver goes over to a station's alternative frequency by itself (AF,
//! on by default): the tuner is then not where it was set. A poll finds it
//! there; what RDS was gathered stays the station's, and starts over with
//! the new frequency's.

use std::io;

use crate::rds::{RdsDecoder, RdsInfo};
use crate::region::Band;
use crate::v4l2::{self, RadioIo, SeekRequest, Units};

/// Opens the device; a test's stands in for `/dev/radio0`
pub type Opener = Box<dyn FnMut() -> io::Result<Box<dyn RadioIo>> + Send>;

/// The chip's volume: all the way, the sound's level being the audio
/// path's, after it
const CHIP_VOLUME: i32 = 255;

/// What a poll found
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Poll {
    /// Where the driver went by itself, kHz
    pub moved_to: Option<u32>,
    /// What RDS says now, if it said something new
    pub rds: Option<RdsInfo>,
    pub signal: u8,
    pub stereo: bool,
}

pub struct Tuner {
    opener: Opener,
    dev: Option<Box<dyn RadioIo>>,
    units: Units,
    band: Band,
    khz: u32,
    /// Where the tuner is, in its own units: what a poll compares with
    at: u32,
    rds: RdsDecoder,
    buf: Vec<u8>,
}

fn not_a_radio() -> io::Error {
    io::Error::new(io::ErrorKind::Unsupported, "the device is not a radio tuner")
}

fn not_open() -> io::Error {
    io::Error::new(io::ErrorKind::NotConnected, "the tuner is off")
}

impl Tuner {
    pub fn new(opener: Opener, band: Band) -> Self {
        Tuner {
            opener,
            dev: None,
            units: Units::LOW,
            band,
            khz: band.low_khz,
            at: 0,
            rds: RdsDecoder::new(),
            // a whole number of blocks
            buf: vec![0; 300],
        }
    }

    /// The tuner on the device that opens: a radio's
    pub fn system() -> Opener {
        Box::new(|| {
            let radio = v4l2::V4l2Radio::open(std::path::Path::new(v4l2::DEVICE))?;
            Ok(Box::new(radio) as Box<dyn RadioIo>)
        })
    }

    pub fn is_open(&self) -> bool {
        self.dev.is_some()
    }

    pub fn khz(&self) -> u32 {
        self.khz
    }

    pub fn band(&self) -> Band {
        self.band
    }

    fn dev(&mut self) -> io::Result<&mut Box<dyn RadioIo>> {
        self.dev.as_mut().ok_or_else(not_open)
    }

    /// On, in a band, on a frequency, muted or not. De-emphasis is set
    /// before tuning, so the first sound is right; a driver without the
    /// control keeps its own, and FM still plays.
    pub fn open(&mut self, band: Band, khz: u32, muted: bool) -> io::Result<u32> {
        let mut dev = (self.opener)()?;
        let caps = dev.capabilities()?;
        if caps & v4l2::CAP_TUNER == 0 || caps & v4l2::CAP_RADIO == 0 {
            return Err(not_a_radio());
        }
        self.units = dev.tuner()?.units();
        self.band = band;
        let _ = dev.set_control(v4l2::CID_TUNE_DEEMPHASIS, deemphasis(band));
        self.dev = Some(dev);

        let started = self.tune(khz).and_then(|khz| {
            let dev = self.dev()?;
            dev.set_control(v4l2::CID_AUDIO_VOLUME, CHIP_VOLUME)?;
            dev.set_control(v4l2::CID_AUDIO_MUTE, muted.into())?;
            Ok(khz)
        });
        if started.is_err() {
            self.dev = None;
        }
        started
    }

    /// Off: muted first, so it goes quiet before it goes, and closed either
    /// way, the driver taking one opener
    pub fn close(&mut self) {
        if let Some(mut dev) = self.dev.take() {
            let _ = dev.set_control(v4l2::CID_AUDIO_MUTE, 1);
        }
        self.rds.reset();
    }

    /// Another region's band, for the seeks and the de-emphasis
    pub fn set_band(&mut self, band: Band) -> io::Result<()> {
        self.band = band;
        if let Some(dev) = self.dev.as_mut() {
            let _ = dev.set_control(v4l2::CID_TUNE_DEEMPHASIS, deemphasis(band));
        }
        Ok(())
    }

    pub fn tune(&mut self, khz: u32) -> io::Result<u32> {
        let units = self.units.from_khz(khz);
        let dev = self.dev()?;
        dev.set_frequency(units)?;
        let at = dev.frequency().unwrap_or(units);
        self.at = at;
        self.khz = khz;
        self.rds.reset();
        Ok(khz)
    }

    pub fn set_mute(&mut self, muted: bool) -> io::Result<()> {
        self.dev()?.set_control(v4l2::CID_AUDIO_MUTE, muted.into())
    }

    /// The next station up or down the band, round past its end: the tuner
    /// seeks by itself. None if there is none, with the tuner back where it
    /// was.
    pub fn seek(&mut self, upward: bool) -> io::Result<Option<u32>> {
        let request = SeekRequest {
            upward,
            wrap: true,
            spacing_hz: self.band.step_khz * 1000,
            low: self.units.from_khz(self.band.low_khz),
            high: self.units.from_khz(self.band.high_khz),
        };
        let back = self.khz;
        let dev = self.dev()?;
        match dev.hw_seek(&request) {
            Ok(()) => {
                let at = dev.frequency()?;
                self.at = at;
                self.khz = self.units.to_khz(at);
                self.rds.reset();
                Ok(Some(self.khz))
            }
            Err(e) => {
                let _ = self.tune(back);
                if e.raw_os_error() == Some(libc::ENODATA) { Ok(None) } else { Err(e) }
            }
        }
    }

    /// Where the tuner is, what RDS says, and the signal
    pub fn poll(&mut self) -> io::Result<Poll> {
        let dev = self.dev.as_mut().ok_or_else(not_open)?;
        let mut poll = Poll::default();

        let at = dev.frequency()?;
        if at != self.at {
            self.at = at;
            self.khz = self.units.to_khz(at);
            self.rds.reset();
            poll.moved_to = Some(self.khz);
        }

        loop {
            let n = dev.read_rds(&mut self.buf)?;
            self.rds.feed(&self.buf[..n]);
            if n < self.buf.len() {
                break;
            }
        }
        if self.rds.take_changes().any() {
            poll.rds = Some(self.rds.info());
        }

        let info = dev.tuner()?;
        poll.signal = info.signal_percent();
        poll.stereo = info.stereo();
        Ok(poll)
    }
}

fn deemphasis(band: Band) -> i32 {
    if band.deemphasis_us == 75 { v4l2::DEEMPHASIS_75_US } else { v4l2::DEEMPHASIS_50_US }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::fake::{ps_groups, tuner_on, units as khz};
    use crate::region::Region;

    #[test]
    fn opens_as_the_android_library_does() {
        let (mut t, air) = tuner_on(&[102_000]);
        assert_eq!(t.open(Region::Americas.band(), 102_000, false).unwrap(), 102_000);
        let a = air.lock().unwrap();
        assert_eq!(a.at, khz(102_000));
        assert_eq!((a.volume, a.muted, a.deemphasis), (Some(255), Some(false), Some(v4l2::DEEMPHASIS_75_US)));
    }

    #[test]
    fn busy_device() {
        let (mut t, air) = tuner_on(&[]);
        air.lock().unwrap().fail_open = true;
        let e = t.open(Region::World.band(), 100_000, false).unwrap_err();
        assert_eq!(e.raw_os_error(), Some(libc::EBUSY));
        assert!(!t.is_open());
    }

    #[test]
    fn close_mutes_first() {
        let (mut t, air) = tuner_on(&[]);
        t.open(Region::World.band(), 100_000, false).unwrap();
        t.close();
        assert!(!t.is_open());
        assert_eq!(air.lock().unwrap().muted, Some(true));
        assert!(t.tune(101_000).is_err());
    }

    #[test]
    fn seeks_both_ways_round_the_band() {
        let (mut t, _) = tuner_on(&[90_000, 102_000]);
        t.open(Region::World.band(), 95_000, false).unwrap();
        assert_eq!(t.seek(true).unwrap(), Some(102_000));
        assert_eq!(t.seek(true).unwrap(), Some(90_000));
        assert_eq!(t.seek(false).unwrap(), Some(102_000));
        assert_eq!(t.khz(), 102_000);
    }

    #[test]
    fn seek_without_a_station_goes_back() {
        let (mut t, air) = tuner_on(&[]);
        t.open(Region::World.band(), 95_000, false).unwrap();
        assert_eq!(t.seek(true).unwrap(), None);
        assert_eq!(t.khz(), 95_000);
        assert_eq!(air.lock().unwrap().at, khz(95_000));
    }

    #[test]
    fn seek_keeps_to_the_band() {
        let (mut t, _) = tuner_on(&[80_000, 90_000]);
        t.open(Region::World.band(), 95_000, false).unwrap();
        assert_eq!(t.seek(true).unwrap(), Some(90_000));
        assert_eq!(t.seek(true).unwrap(), Some(90_000));
    }

    #[test]
    fn poll_finds_an_af_jump_and_rds() {
        let (mut t, air) = tuner_on(&[102_000]);
        t.open(Region::World.band(), 102_000, false).unwrap();
        let p = t.poll().unwrap();
        assert_eq!((p.moved_to, p.rds.is_none(), p.signal, p.stereo), (None, true, 49, true));

        air.lock().unwrap().rds = ps_groups(0x7201, b"RADIO 1 ");
        let p = t.poll().unwrap();
        assert_eq!(p.rds.unwrap().ps, "RADIO 1");

        air.lock().unwrap().at = khz(98_300);
        let p = t.poll().unwrap();
        assert_eq!(p.moved_to, Some(98_300));
        assert_eq!(t.khz(), 98_300);
        assert_eq!((p.signal, p.stereo), (0, false));
    }

    #[test]
    fn tune_forgets_the_last_stations_rds() {
        let (mut t, air) = tuner_on(&[102_000]);
        t.open(Region::World.band(), 102_000, false).unwrap();
        air.lock().unwrap().rds = ps_groups(0x7201, b"RADIO 1 ");
        t.poll().unwrap();
        t.tune(98_300).unwrap();
        // nothing new: an empty poll says nothing of RDS
        assert_eq!(t.poll().unwrap().rds, None);
    }
}
