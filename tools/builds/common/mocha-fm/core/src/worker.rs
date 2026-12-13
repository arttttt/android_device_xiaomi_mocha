//! The tuner on a thread of its own, as the Android app's service has it on
//! its HandlerThread: a seek holds the caller until the tuner is on a
//! station, and the window must not wait for that. The thread takes
//! commands one after another and tells what came of them as events;
//! while the tuner is on and nothing else is asked, it polls it twice a
//! second for RDS, an AF jump and the signal.

use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::mpsc::{self, RecvTimeoutError};
use std::thread;
use std::time::Duration;

use crate::rds::RdsInfo;
use crate::region::Band;
use crate::tuner::Tuner;

const POLL_EVERY: Duration = Duration::from_millis(500);

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Command {
    PowerUp { band: Band, khz: u32 },
    PowerDown,
    Tune(u32),
    Seek { upward: bool },
    /// Every station of the band; see [`Worker::scan`]
    Scan { band: Band },
    SetBand(Band),
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Event {
    PoweredUp(u32),
    PowerUpFailed(String),
    PoweredDown,
    /// The tuner went off by itself: the device failed
    Lost(String),
    Tuned(u32),
    /// Where a seek ended; None: no station, the tuner where it was
    Sought(Option<u32>),
    /// The driver went over to an alternative frequency
    Moved(u32),
    Rds(RdsInfo),
    Signal { percent: u8, stereo: bool },
    ScanFound { khz: u32, found: usize },
    ScanDone { found: Vec<u32>, cancelled: bool },
    Failed(String),
}

pub struct Worker {
    tx: Option<mpsc::Sender<Command>>,
    cancel: Arc<AtomicBool>,
}

impl Worker {
    pub fn spawn(tuner: Tuner, emit: impl Fn(Event) + Send + 'static) -> Self {
        let (tx, rx) = mpsc::channel();
        let cancel = Arc::new(AtomicBool::new(false));
        let mut run = Run { tuner, emit: Box::new(emit), cancel: cancel.clone(), signal: None };
        thread::Builder::new()
            .name("tuner".into())
            .spawn(move || run.serve(rx))
            .expect("a thread for the tuner");
        Worker { tx: Some(tx), cancel }
    }

    pub fn send(&self, command: Command) {
        if let Some(tx) = &self.tx {
            let _ = tx.send(command);
        }
    }

    /// A scan: the band's stations, from its bottom up, one seek after
    /// another, each found told as it is; at the end, the tuner back where
    /// it was. A stop asked for before it starts is kept.
    pub fn scan(&self, band: Band) {
        self.cancel.store(false, Ordering::SeqCst);
        self.send(Command::Scan { band });
    }

    /// Ends a scan after the seek it is in: a seek cannot be stopped
    pub fn stop_scan(&self) {
        self.cancel.store(true, Ordering::SeqCst);
    }
}

/// The thread is let go, not waited for: it closes the tuner and ends once
/// what it is in is done, and a seek in the driver may take seconds, which
/// the window dropping the worker must not wait. A process that ends
/// first closes the device, and the driver turns the chip off then.
impl Drop for Worker {
    fn drop(&mut self) {
        self.cancel.store(true, Ordering::SeqCst);
        self.tx = None;
    }
}

struct Run {
    tuner: Tuner,
    emit: Box<dyn Fn(Event) + Send>,
    cancel: Arc<AtomicBool>,
    /// The signal last told
    signal: Option<(u8, bool)>,
}

impl Run {
    fn serve(&mut self, rx: mpsc::Receiver<Command>) {
        loop {
            let command = if self.tuner.is_open() {
                match rx.recv_timeout(POLL_EVERY) {
                    Ok(c) => Some(c),
                    Err(RecvTimeoutError::Timeout) => None,
                    Err(RecvTimeoutError::Disconnected) => break,
                }
            } else {
                match rx.recv() {
                    Ok(c) => Some(c),
                    Err(_) => break,
                }
            };
            match command {
                Some(c) => self.handle(c),
                None => self.poll(),
            }
        }
        self.tuner.close();
    }

    fn emit(&self, event: Event) {
        (self.emit)(event);
    }

    fn handle(&mut self, command: Command) {
        match command {
            Command::PowerUp { band, khz } => {
                self.tuner.close();
                self.signal = None;
                match self.tuner.open(band, khz, false) {
                    Ok(khz) => self.emit(Event::PoweredUp(khz)),
                    Err(e) => self.emit(Event::PowerUpFailed(e.to_string())),
                }
            }
            Command::PowerDown => {
                self.tuner.close();
                self.emit(Event::PoweredDown);
            }
            Command::Tune(khz) => match self.tuner.tune(khz) {
                Ok(khz) => {
                    self.signal = None;
                    self.emit(Event::Tuned(khz));
                }
                Err(e) => self.emit(Event::Failed(e.to_string())),
            },
            Command::Seek { upward } => {
                // quiet while it seeks: the tuner plays what it passes
                let _ = self.tuner.set_mute(true);
                let found = self.tuner.seek(upward);
                let _ = self.tuner.set_mute(false);
                match found {
                    Ok(found) => {
                        self.signal = None;
                        self.emit(Event::Sought(found));
                    }
                    Err(e) => self.emit(Event::Failed(e.to_string())),
                }
            }
            Command::Scan { band } => self.scan(band),
            Command::SetBand(band) => {
                let _ = self.tuner.set_band(band);
            }
        }
    }

    fn poll(&mut self) {
        match self.tuner.poll() {
            Ok(p) => {
                if let Some(khz) = p.moved_to {
                    self.emit(Event::Moved(khz));
                }
                if let Some(rds) = p.rds {
                    self.emit(Event::Rds(rds));
                }
                if self.signal != Some((p.signal, p.stereo)) {
                    self.signal = Some((p.signal, p.stereo));
                    self.emit(Event::Signal { percent: p.signal, stereo: p.stereo });
                }
            }
            Err(e) => {
                self.tuner.close();
                self.emit(Event::Lost(e.to_string()));
            }
        }
    }

    /// From the top of the band up, round to its bottom: the first station
    /// found is the lowest, and the scan is through when a seek comes back
    /// to one already found
    fn scan(&mut self, band: Band) {
        let was_open = self.tuner.is_open();
        let back = self.tuner.khz();
        let started = if was_open {
            self.tuner.set_band(band).and_then(|_| self.tuner.set_mute(true))
        } else {
            self.tuner.open(band, band.high_khz, true).map(|_| ())
        };
        if let Err(e) = started {
            self.emit(Event::Failed(e.to_string()));
            self.emit(Event::ScanDone { found: Vec::new(), cancelled: false });
            return;
        }

        let mut found: Vec<u32> = Vec::new();
        let mut cancelled = false;
        let mut failed = None;
        if let Err(e) = self.tuner.tune(band.high_khz) {
            failed = Some(e);
        }
        for _ in 0..band.channels() {
            if failed.is_some() {
                break;
            }
            if self.cancel.load(Ordering::SeqCst) {
                cancelled = true;
                break;
            }
            match self.tuner.seek(true) {
                Ok(Some(khz)) if found.last().is_none_or(|&last| khz > last) => {
                    found.push(khz);
                    self.emit(Event::ScanFound { khz, found: found.len() });
                }
                Ok(_) => break,
                Err(e) => failed = Some(e),
            }
        }

        if was_open {
            let _ = self.tuner.tune(band.clamp(back));
            let _ = self.tuner.set_mute(false);
            self.signal = None;
        } else {
            self.tuner.close();
        }
        if let Some(e) = failed {
            self.emit(Event::Failed(e.to_string()));
        }
        self.emit(Event::ScanDone { found, cancelled });
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::region::Region;
    use crate::fake::{units as khz, ps_groups, tuner_on};
    use std::sync::mpsc::Receiver;

    #[test]
    fn dropping_it_does_not_wait_for_the_tuner() {
        let (w, _rx, air) = worker_on(&[95_000]);
        w.send(Command::PowerUp { band: Region::World.band(), khz: 95_000 });
        // the tuner busy, as in a seek the driver takes seconds over
        let held = air.lock().unwrap();
        let t = std::time::Instant::now();
        drop(w);
        assert!(t.elapsed() < Duration::from_millis(100));
        drop(held);
    }

    fn worker_on(stations: &[u32]) -> (Worker, Receiver<Event>, Arc<std::sync::Mutex<crate::fake::Air>>) {
        let (tuner, air) = tuner_on(stations);
        let (tx, rx) = mpsc::channel();
        let w = Worker::spawn(tuner, move |e| {
            let _ = tx.send(e);
        });
        (w, rx, air)
    }

    fn next(rx: &Receiver<Event>) -> Event {
        loop {
            match rx.recv_timeout(Duration::from_secs(5)).expect("an event") {
                // the poll's: not what these tests are after
                Event::Signal { .. } => continue,
                e => return e,
            }
        }
    }

    #[test]
    fn power_up_seek_and_down() {
        let (w, rx, air) = worker_on(&[90_000, 102_000]);
        let band = Region::World.band();
        w.send(Command::PowerUp { band, khz: 95_000 });
        assert_eq!(next(&rx), Event::PoweredUp(95_000));
        w.send(Command::Seek { upward: true });
        assert_eq!(next(&rx), Event::Sought(Some(102_000)));
        assert_eq!(air.lock().unwrap().muted, Some(false));
        w.send(Command::Tune(90_000));
        assert_eq!(next(&rx), Event::Tuned(90_000));
        w.send(Command::PowerDown);
        assert_eq!(next(&rx), Event::PoweredDown);
        assert_eq!(air.lock().unwrap().muted, Some(true));
    }

    #[test]
    fn power_up_failure_is_told() {
        let (w, rx, air) = worker_on(&[]);
        air.lock().unwrap().fail_open = true;
        w.send(Command::PowerUp { band: Region::World.band(), khz: 95_000 });
        assert!(matches!(next(&rx), Event::PowerUpFailed(_)));
    }

    #[test]
    fn polls_tell_of_rds_and_af() {
        let (w, rx, air) = worker_on(&[102_000]);
        w.send(Command::PowerUp { band: Region::World.band(), khz: 102_000 });
        assert_eq!(next(&rx), Event::PoweredUp(102_000));
        air.lock().unwrap().rds = ps_groups(0x7201, b"RADIO 1 ");
        match next(&rx) {
            Event::Rds(info) => assert_eq!(info.ps, "RADIO 1"),
            e => panic!("{e:?}"),
        }
        air.lock().unwrap().at = khz(98_300);
        assert_eq!(next(&rx), Event::Moved(98_300));
    }

    #[test]
    fn scan_while_off_finds_all_and_closes() {
        let (w, rx, air) = worker_on(&[108_000, 87_500, 99_000]);
        w.scan(Region::World.band());
        assert_eq!(next(&rx), Event::ScanFound { khz: 87_500, found: 1 });
        assert_eq!(next(&rx), Event::ScanFound { khz: 99_000, found: 2 });
        assert_eq!(next(&rx), Event::ScanFound { khz: 108_000, found: 3 });
        assert_eq!(
            next(&rx),
            Event::ScanDone { found: vec![87_500, 99_000, 108_000], cancelled: false }
        );
        let a = air.lock().unwrap();
        assert_eq!((a.opens, a.muted), (1, Some(true)));
    }

    #[test]
    fn scan_while_on_goes_back_and_plays() {
        let (w, rx, air) = worker_on(&[90_000, 99_000]);
        let band = Region::World.band();
        w.send(Command::PowerUp { band, khz: 99_000 });
        assert_eq!(next(&rx), Event::PoweredUp(99_000));
        w.scan(band);
        assert!(matches!(next(&rx), Event::ScanFound { .. }));
        assert!(matches!(next(&rx), Event::ScanFound { .. }));
        assert_eq!(next(&rx), Event::ScanDone { found: vec![90_000, 99_000], cancelled: false });
        let a = air.lock().unwrap();
        assert_eq!((a.at, a.muted), (khz(99_000), Some(false)));
    }

    #[test]
    fn scan_with_nothing_on_air() {
        let (w, rx, _) = worker_on(&[]);
        w.scan(Region::World.band());
        assert_eq!(next(&rx), Event::ScanDone { found: vec![], cancelled: false });
    }

    #[test]
    fn stop_before_the_scan_starts_is_kept() {
        let (w, rx, air) = worker_on(&[90_000, 99_000]);
        // the thread held in a power up, at the device, while the scan and
        // its stop come
        let held = air.lock().unwrap();
        w.send(Command::PowerUp { band: Region::World.band(), khz: 99_000 });
        w.scan(Region::World.band());
        w.stop_scan();
        drop(held);
        assert_eq!(next(&rx), Event::PoweredUp(99_000));
        assert_eq!(next(&rx), Event::ScanDone { found: vec![], cancelled: true });
    }
}
