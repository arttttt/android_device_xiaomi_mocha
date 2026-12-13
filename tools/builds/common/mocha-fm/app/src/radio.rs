//! The radio as the app's windows and MPRIS see it, as the Android app's
//! FmService has it: on and off, the station it is on and what it sends,
//! seeks and steps, favorites, the scan, the region, and where it plays.
//! The tuner is the worker thread's; the sound is PulseAudio's.
//!
//! Headphones are the antenna: the radio comes on only with them in, and
//! goes off when they come out.

use std::cell::{Cell, RefCell};
use std::path::PathBuf;
use std::rc::{Rc, Weak};

use fm_core::format_mhz;
use fm_core::rds::RdsInfo;
use fm_core::region::{Band, Region};
use fm_core::route;
use fm_core::stations::{Station, StationStore};
use fm_core::tuner::{Opener, Tuner};
use fm_core::worker::{Command, Event, Worker};
use gtk::glib;

use crate::audio::{Audio, AudioEvent, Sink, Sound};

/// Where the radio starts the first time
const FIRST_KHZ: u32 = 100_000;

const KEY_FREQUENCY: &str = "frequency";
const KEY_REGION: &str = "region";
/// The first play seeks to a station, as Android's does
const KEY_PLAYED: &str = "played";
/// The station list scans the first time it is opened
const KEY_SCANNED: &str = "scanned";

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Power {
    Off,
    Starting,
    On,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct ScanProgress {
    pub khz: u32,
    pub found: usize,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct State {
    pub power: Power,
    /// A tune, seek or scan under way: the controls wait for it
    pub busy: bool,
    pub khz: u32,
    /// The user's name for the station, else its own
    pub title: String,
    pub text: String,
    pub stereo: bool,
    pub signal: u8,
    pub favorite: bool,
    pub headphones: bool,
    /// Playing on the speaker, the headphones only the antenna
    pub speaker: bool,
    pub scan: Option<ScanProgress>,
    pub region: Region,
}

impl State {
    /// What MPRIS and a notification call it
    pub fn display_title(&self) -> String {
        if self.title.is_empty() { format!("{} MHz", format_mhz(self.khz)) } else { self.title.clone() }
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Change {
    State,
    /// The stations known, or what is known of them
    Stations,
    ScanDone { found: usize, cancelled: bool },
    Error(String),
}

type Listener = Rc<dyn Fn(&Change)>;

pub struct Radio {
    worker: Worker,
    audio: Rc<dyn Sound>,
    store: StationStore,
    state: RefCell<State>,
    listeners: RefCell<Vec<Listener>>,
    /// A scan waits on the power up it came with
    scan_after_power_up: Cell<bool>,
    /// Itself, for what calls back later
    me: Weak<Radio>,
}

fn data_dir() -> PathBuf {
    glib::user_data_dir().join("mocha-fm")
}

impl Radio {
    /// The radio on the tablet: /dev/radio0, PulseAudio, and the stations in
    /// the user's data directory
    pub fn new(app_id: &str) -> Result<Rc<Radio>, String> {
        let dir = data_dir();
        std::fs::create_dir_all(&dir).map_err(|e| format!("{}: {e}", dir.display()))?;
        let store = StationStore::open(&dir.join("stations.db")).map_err(|e| e.to_string())?;
        let (audio_tx, audio_rx) = async_channel::unbounded();
        let audio = Audio::new(app_id, audio_tx)?;
        Ok(Radio::with(store, Tuner::system(), Rc::new(audio), audio_rx))
    }

    /// The radio on these: the tuner as the opener opens it, the sound, and
    /// what the sound says, on the thread's main context
    pub fn with(
        store: StationStore,
        tuner: Opener,
        audio: Rc<dyn Sound>,
        audio_rx: async_channel::Receiver<AudioEvent>,
    ) -> Rc<Radio> {
        let region = store
            .setting(KEY_REGION)
            .ok()
            .flatten()
            .and_then(|id| Region::from_id(&id))
            .unwrap_or_else(Region::detect);
        let band = region.band();
        let khz = store
            .setting(KEY_FREQUENCY)
            .ok()
            .flatten()
            .and_then(|k| k.parse().ok())
            .unwrap_or(FIRST_KHZ);
        let khz = band.clamp(khz);

        let (tuner_tx, tuner_rx) = async_channel::unbounded();
        let worker = Worker::spawn(Tuner::new(tuner, band), move |e| {
            let _ = tuner_tx.send_blocking(e);
        });

        let radio = Rc::new_cyclic(|me| Radio {
            me: me.clone(),
            worker,
            audio,
            store,
            state: RefCell::new(State {
                power: Power::Off,
                busy: false,
                khz,
                title: String::new(),
                text: String::new(),
                stereo: false,
                signal: 0,
                favorite: false,
                headphones: false,
                speaker: false,
                scan: None,
                region,
            }),
            listeners: RefCell::new(Vec::new()),
            scan_after_power_up: Cell::new(false),
        });
        radio.show_station(khz);

        let weak = Rc::downgrade(&radio);
        glib::spawn_future_local(async move {
            while let Ok(event) = tuner_rx.recv().await {
                let Some(radio) = weak.upgrade() else { break };
                radio.on_tuner(event);
            }
        });
        let weak: Weak<Radio> = Rc::downgrade(&radio);
        glib::spawn_future_local(async move {
            while let Ok(event) = audio_rx.recv().await {
                let Some(radio) = weak.upgrade() else { break };
                radio.on_audio(event);
            }
        });
        radio
    }

    pub fn state(&self) -> State {
        self.state.borrow().clone()
    }

    pub fn connect(&self, listener: impl Fn(&Change) + 'static) {
        self.listeners.borrow_mut().push(Rc::new(listener));
    }

    fn notify(&self, change: Change) {
        let listeners = self.listeners.borrow().clone();
        for l in listeners {
            l(&change);
        }
    }

    fn update(&self, f: impl FnOnce(&mut State)) {
        let before = self.state();
        f(&mut self.state.borrow_mut());
        if *self.state.borrow() != before {
            self.notify(Change::State);
        }
    }

    fn error(&self, message: impl Into<String>) {
        self.notify(Change::Error(message.into()));
    }

    fn band(&self) -> Band {
        self.state.borrow().region.band()
    }

    pub fn stations(&self) -> Vec<Station> {
        self.store.stations().unwrap_or_default()
    }

    pub fn favorites(&self) -> Vec<Station> {
        self.store.favorites().unwrap_or_default()
    }

    /// The station list opened for the first time, or empty: time to scan
    pub fn wants_scan(&self) -> bool {
        let never = self.store.setting(KEY_SCANNED).ok().flatten().is_none();
        never || self.stations().is_empty()
    }

    // --- on and off

    pub fn toggle(&self) {
        if self.state.borrow().power == Power::Off {
            self.power_up();
        } else {
            self.power_down();
        }
    }

    pub fn power_up(&self) {
        let (power, headphones, khz) = {
            let s = self.state.borrow();
            (s.power, s.headphones, s.khz)
        };
        if power != Power::Off {
            return;
        }
        if !headphones {
            self.error("Plug in headphones: they are the radio's antenna");
            return;
        }
        self.update(|s| {
            s.power = Power::Starting;
            s.busy = true;
        });
        self.worker.send(Command::PowerUp { band: self.band(), khz });
    }

    pub fn power_down(&self) {
        if self.state.borrow().power == Power::Off {
            return;
        }
        self.audio.stop_fm();
        self.scan_after_power_up.set(false);
        // the scan ends as well, with what it found so far
        if self.state.borrow().scan.is_some() {
            self.worker.stop_scan();
        }
        // back to the headphones, for what else plays
        let speaker_on = self.audio.sink().filter(|s| s.active.as_deref() == Some(route::SPEAKER));
        if let Some(sink) = speaker_on.filter(|_| self.state.borrow().speaker)
            && let Some(phones) = route::headphones(&sink.ports)
        {
            self.audio.set_port(phones);
        }
        self.worker.send(Command::PowerDown);
        self.update(|s| {
            s.power = Power::Off;
            s.busy = false;
            s.stereo = false;
            s.signal = 0;
        });
    }

    // --- tuning

    /// A station to play: tuned to, the radio on if it was off
    pub fn tune(&self, khz: u32) {
        let (power, busy) = {
            let s = self.state.borrow();
            (s.power, s.busy)
        };
        if busy {
            return;
        }
        match power {
            Power::On => {
                self.update(|s| s.busy = true);
                self.worker.send(Command::Tune(khz));
            }
            Power::Off => {
                self.show_station(khz);
                self.notify(Change::State);
                if self.state.borrow().headphones {
                    self.power_up();
                }
            }
            Power::Starting => {}
        }
    }

    /// Whether the radio plays, idle: steps and seeks are for then only, as
    /// in Android's, where their buttons go grey with the radio off
    fn playing_idle(&self) -> bool {
        let s = self.state.borrow();
        s.power == Power::On && !s.busy
    }

    pub fn step(&self, up: bool) {
        if !self.playing_idle() {
            return;
        }
        let band = self.band();
        let khz = self.state.borrow().khz;
        self.tune(if up { band.step_up(khz) } else { band.step_down(khz) });
    }

    pub fn seek(&self, up: bool) {
        if !self.playing_idle() {
            return;
        }
        self.update(|s| s.busy = true);
        self.worker.send(Command::Seek { upward: up });
    }

    // --- favorites

    pub fn toggle_favorite(&self) {
        let (khz, on) = {
            let s = self.state.borrow();
            (s.khz, !s.favorite)
        };
        self.set_favorite(khz, on);
    }

    pub fn set_favorite(&self, khz: u32, on: bool) {
        if let Err(e) = self.store.set_favorite(khz, on) {
            self.error(e.to_string());
            return;
        }
        self.refresh_current();
        self.notify(Change::Stations);
    }

    pub fn rename(&self, khz: u32, name: &str) {
        if let Err(e) = self.store.rename(khz, name) {
            self.error(e.to_string());
            return;
        }
        self.refresh_current();
        self.notify(Change::Stations);
    }

    pub fn station(&self, khz: u32) -> Option<Station> {
        self.store.station(khz).ok().flatten()
    }

    /// The station on the frequency is a favorite, on it or another of its
    /// frequencies
    pub fn is_favorite(&self, khz: u32) -> bool {
        self.store.is_favorite(khz).unwrap_or(false)
    }

    // --- the scan

    pub fn scan(&self) {
        if self.state.borrow().scan.is_some() {
            return;
        }
        if !self.state.borrow().headphones {
            self.error("Plug in headphones: they are the radio's antenna");
            return;
        }
        if self.state.borrow().busy {
            return;
        }
        // the radio on first, as Android's service does, and playing after
        if self.state.borrow().power == Power::Off {
            self.scan_after_power_up.set(true);
            self.power_up();
            return;
        }
        let band = self.band();
        let _ = self.store.clear_found();
        self.update(|s| {
            s.busy = true;
            s.scan = Some(ScanProgress { khz: band.low_khz, found: 0 });
        });
        self.notify(Change::Stations);
        self.worker.scan(band);
    }

    pub fn stop_scan(&self) {
        self.worker.stop_scan();
    }

    // --- settings

    pub fn set_region(&self, region: Region) {
        if self.state.borrow().region == region || self.state.borrow().scan.is_some() {
            return;
        }
        let was_on = self.state.borrow().power != Power::Off;
        self.power_down();
        let _ = self.store.set_setting(KEY_REGION, region.id());
        let _ = self.store.clear_found();
        let band = region.band();
        self.worker.send(Command::SetBand(band));
        self.update(|s| s.region = region);
        let khz = band.clamp(self.state.borrow().khz);
        self.show_station(khz);
        self.notify(Change::State);
        self.notify(Change::Stations);
        if was_on {
            self.power_up();
        }
    }

    pub fn set_speaker(&self, on: bool) {
        self.update(|s| s.speaker = on);
        if self.state.borrow().power == Power::On {
            self.route();
        }
    }

    /// The droid sink's port to the one FM should play on
    fn route(&self) {
        let speaker = self.state.borrow().speaker;
        let Some(sink) = self.audio.sink() else { return };
        if let Some(port) = route::fm_port(&sink.ports, speaker)
            && sink.active.as_deref() != Some(port)
        {
            self.audio.set_port(port);
        }
    }

    // --- what the station is

    /// The station on a frequency, as far as it is known: the radio's
    /// frequency, kept for the next start
    fn show_station(&self, khz: u32) {
        let _ = self.store.set_setting(KEY_FREQUENCY, &khz.to_string());
        let station = self.station(khz).unwrap_or_default();
        let favorite = self.store.is_favorite(khz).unwrap_or(false);
        let mut s = self.state.borrow_mut();
        s.khz = khz;
        s.title = station.title().to_string();
        s.text = String::new();
        s.stereo = false;
        s.signal = 0;
        s.favorite = favorite;
    }

    /// What the user changed of the current station: its star and name
    fn refresh_current(&self) {
        let khz = self.state.borrow().khz;
        let station = self.station(khz).unwrap_or_default();
        let favorite = self.store.is_favorite(khz).unwrap_or(false);
        self.update(|s| {
            s.favorite = favorite;
            if !station.title().is_empty() {
                s.title = station.title().to_string();
            }
        });
    }

    fn take_rds(&self, rds: RdsInfo) {
        let khz = self.state.borrow().khz;
        let known = self.station(khz).unwrap_or_default();
        let _ = self.store.update_rds(khz, &rds);
        let station = self.station(khz).unwrap_or_default();
        let favorite = self.store.is_favorite(khz).unwrap_or(false);
        self.update(|s| {
            s.title = station.title().to_string();
            s.text = rds.rt.clone();
            s.favorite = favorite;
        });
        if known.title() != station.title() || known.pi != station.pi {
            self.notify(Change::Stations);
        }
    }

    // --- events

    fn on_tuner(&self, event: Event) {
        match event {
            Event::PoweredUp(khz) => {
                if self.state.borrow().power != Power::Starting {
                    return;
                }
                self.show_station(khz);
                self.update(|s| {
                    s.power = Power::On;
                    s.busy = false;
                });
                self.route();
                let weak = self.me.clone();
                self.audio.start_fm(Box::new(move |r| {
                    if let (Err(e), Some(radio)) = (r, weak.upgrade()) {
                        radio.error(e);
                        radio.power_down();
                    }
                }));
                let first = self.store.setting(KEY_PLAYED).ok().flatten().is_none();
                let _ = self.store.set_setting(KEY_PLAYED, "1");
                if self.scan_after_power_up.take() {
                    self.scan();
                } else if first {
                    self.seek(false);
                }
            }
            Event::PowerUpFailed(message) => {
                self.scan_after_power_up.set(false);
                self.update(|s| {
                    s.power = Power::Off;
                    s.busy = false;
                });
                self.error(format!("The tuner did not come on: {message}"));
            }
            Event::PoweredDown => {}
            Event::Lost(message) => {
                self.power_down();
                self.error(format!("The tuner went off: {message}"));
            }
            // what was on its way as the radio went off, its sound failing
            // to come on, say: the next power up tunes anew
            Event::Tuned(_) | Event::Sought(_) if self.state.borrow().power == Power::Off => {}
            Event::Tuned(khz) => {
                self.show_station(khz);
                self.update(|s| s.busy = false);
            }
            Event::Sought(Some(khz)) => {
                self.show_station(khz);
                self.update(|s| s.busy = false);
            }
            Event::Sought(None) => {
                self.update(|s| s.busy = false);
                self.error("No station found");
            }
            Event::Moved(khz) => {
                let from = self.state.borrow().khz;
                let _ = self.store.moved(from, khz);
                self.show_station(khz);
                self.notify(Change::State);
            }
            Event::Rds(rds) => self.take_rds(rds),
            Event::Signal { percent, stereo } => self.update(|s| {
                s.signal = percent;
                s.stereo = stereo;
            }),
            Event::ScanFound { khz, found } => {
                let _ = self.store.add_found(khz);
                self.update(|s| s.scan = Some(ScanProgress { khz, found }));
                self.notify(Change::Stations);
            }
            Event::ScanDone { found, cancelled } => {
                let _ = self.store.set_setting(KEY_SCANNED, "1");
                self.update(|s| {
                    s.scan = None;
                    s.busy = false;
                });
                self.notify(Change::Stations);
                self.notify(Change::ScanDone { found: found.len(), cancelled });
            }
            Event::Failed(message) => {
                self.update(|s| s.busy = false);
                self.error(message);
            }
        }
    }

    fn on_audio(&self, event: AudioEvent) {
        match event {
            AudioEvent::Sink(sink) => self.take_sink(&sink),
            AudioEvent::Lost(message) => {
                self.power_down();
                self.update(|s| {
                    s.headphones = false;
                    s.speaker = false;
                });
                self.error(message);
            }
        }
    }

    fn take_sink(&self, sink: &Sink) {
        let headphones = route::headphones(&sink.ports).is_some();
        let was = self.state.borrow().headphones;
        self.update(|s| {
            s.headphones = headphones;
            if !headphones {
                s.speaker = false;
            }
        });
        if was && !headphones {
            if self.state.borrow().scan.is_some() {
                self.stop_scan();
            }
            if self.state.borrow().power != Power::Off {
                self.power_down();
                self.error("Headphones out: the radio needs them as its antenna");
            }
        }
    }
}

#[cfg(test)]
mod tests;
