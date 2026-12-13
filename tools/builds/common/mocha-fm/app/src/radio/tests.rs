//! The radio as the windows see it, on fm-core's fake air and a sound that
//! behaves as PulseAudio's droid sink does: the tuner's thread runs for
//! real, its events come through the main context, and the test turns that
//! context until what it waits for has happened.

use std::cell::RefCell;
use std::rc::Rc;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use fm_core::fake::{self, Air, ps_groups, units};
use fm_core::route::{Port, SPEAKER, WIRED};

use super::*;

/// The droid sink: the speaker, and the headphones as the jack says.
/// Plugged in, PulseAudio moves the sink onto them, as module-droid-card
/// does; out, back onto the speaker.
struct FakeSound {
    sink: RefCell<Sink>,
    calls: RefCell<Vec<String>>,
    /// The next start_fm fails with this
    refuse: RefCell<Option<String>>,
    /// The server went away: nothing more comes from it, and nothing gets
    /// to it
    gone: std::cell::Cell<bool>,
    events: async_channel::Sender<AudioEvent>,
}

impl FakeSound {
    fn new(events: async_channel::Sender<AudioEvent>) -> Self {
        let port = |name: &str, available| Port { name: name.into(), available };
        FakeSound {
            sink: RefCell::new(Sink {
                name: "sink.primary_output".into(),
                ports: vec![port(SPEAKER, true), port(WIRED[0], false)],
                active: Some(SPEAKER.into()),
            }),
            calls: RefCell::new(Vec::new()),
            refuse: RefCell::new(None),
            gone: std::cell::Cell::new(false),
            events,
        }
    }

    fn plug(&self, headphones: bool) {
        {
            let mut sink = self.sink.borrow_mut();
            sink.ports[1].available = headphones;
            sink.active = Some(if headphones { WIRED[0] } else { SPEAKER }.into());
        }
        self.changed();
    }

    fn lose(&self) {
        self.gone.set(true);
        let _ = self.events.send_blocking(AudioEvent::Lost("PulseAudio went away".into()));
    }

    fn changed(&self) {
        if self.gone.get() {
            return;
        }
        let _ = self.events.send_blocking(AudioEvent::Sink(self.sink.borrow().clone()));
    }

    fn active(&self) -> String {
        self.sink.borrow().active.clone().unwrap_or_default()
    }

    fn calls(&self) -> Vec<String> {
        self.calls.borrow().clone()
    }
}

impl Sound for FakeSound {
    fn sink(&self) -> Option<Sink> {
        Some(self.sink.borrow().clone())
    }

    /// Answered from the main context later, as PulseAudio answers
    fn start_fm(&self, done: Box<dyn FnOnce(Result<(), String>)>) {
        self.calls.borrow_mut().push("start".into());
        let refused = self.refuse.borrow_mut().take();
        glib::spawn_future_local(async move { done(refused.map_or(Ok(()), Err)) });
    }

    fn stop_fm(&self) {
        self.calls.borrow_mut().push("stop".into());
    }

    fn set_port(&self, port: &str) {
        self.calls.borrow_mut().push(format!("port {port}"));
        self.sink.borrow_mut().active = Some(port.into());
        self.changed();
    }

    fn settle(&self, done: Box<dyn FnOnce()>) {
        self.calls.borrow_mut().push("settle".into());
        glib::spawn_future_local(async move { done() });
    }
}

struct Bench {
    ctx: glib::MainContext,
    radio: Rc<Radio>,
    sound: Rc<FakeSound>,
    air: Arc<Mutex<Air>>,
    changes: Rc<RefCell<Vec<Change>>>,
}

/// A radio on the World band with stations on these frequencies, kHz, and
/// these settings kept from before
fn bench(stations: &[u32], settings: &[(&str, &str)], test: impl FnOnce(&Bench)) {
    let ctx = glib::MainContext::new();
    ctx.with_thread_default(|| {
        let (radio, sound, air) = rig(stations, settings);
        let changes = Rc::new(RefCell::new(Vec::new()));
        let c = changes.clone();
        radio.connect(move |change| c.borrow_mut().push(change.clone()));
        test(&Bench { ctx: ctx.clone(), radio, sound, air, changes });
    })
    .unwrap();
}

/// The radio, its sound and its air, in the thread's default main context
fn rig(stations: &[u32], settings: &[(&str, &str)]) -> (Rc<Radio>, Rc<FakeSound>, Arc<Mutex<Air>>) {
    let store = StationStore::open_in_memory().unwrap();
    store.set_setting(KEY_REGION, Region::World.id()).unwrap();
    for (key, value) in settings {
        store.set_setting(key, value).unwrap();
    }
    let (opener, air) = fake::air(stations);
    let (tx, rx) = async_channel::unbounded();
    let sound = Rc::new(FakeSound::new(tx));
    let radio = Radio::with(store, opener, sound.clone(), rx);
    (radio, sound, air)
}

impl Bench {
    /// The main context turned until done says so
    fn until(&self, what: &str, done: impl Fn(&Bench) -> bool) {
        let end = Instant::now() + Duration::from_secs(5);
        while !done(self) {
            assert!(Instant::now() < end, "no {what}: {:?}", self.radio.state());
            if !self.ctx.iteration(false) {
                std::thread::sleep(Duration::from_millis(1));
            }
        }
    }

    fn plug(&self, headphones: bool) {
        self.sound.plug(headphones);
        self.until("jack", |b| b.radio.state().headphones == headphones);
    }

    /// Headphones in, the radio on and settled
    fn play(&self) {
        self.plug(true);
        self.radio.toggle();
        self.until("power", |b| {
            let s = b.radio.state();
            s.power == Power::On && !s.busy
        });
    }

    fn errors(&self) -> Vec<String> {
        let changes = self.changes.borrow();
        changes
            .iter()
            .filter_map(|c| match c {
                Change::Error(e) => Some(e.clone()),
                _ => None,
            })
            .collect()
    }

    fn scan_done(&self) -> Option<(usize, bool)> {
        self.changes.borrow().iter().find_map(|c| match *c {
            Change::ScanDone { found, cancelled } => Some((found, cancelled)),
            _ => None,
        })
    }

    fn air(&self) -> std::sync::MutexGuard<'_, Air> {
        self.air.lock().unwrap()
    }
}

#[test]
fn without_headphones_it_does_not_come_on() {
    bench(&[95_000], &[], |b| {
        b.radio.toggle();
        assert_eq!(b.radio.state().power, Power::Off);
        assert!(b.errors()[0].contains("headphones"), "{:?}", b.errors());
        assert_eq!(b.air().opens, 0);
        assert!(b.sound.calls().is_empty());
    });
}

#[test]
fn the_first_play_seeks_down_to_a_station() {
    // it starts on 100.0, as Android's does
    bench(&[95_000, 102_000], &[], |b| {
        b.play();
        b.until("station", |b| b.radio.state().khz == 95_000);
        assert_eq!(b.air().at, units(95_000));
        assert_eq!(b.air().muted, Some(false));
        // on the headphones already: the port stays
        assert_eq!(b.sound.calls(), ["start"]);
    });
}

#[test]
fn a_later_play_stays_on_its_station() {
    bench(&[95_000, 102_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "102000")], |b| {
        // a seek would have left it busy
        b.play();
        assert_eq!(b.radio.state().khz, 102_000);
        assert_eq!(b.air().at, units(102_000));
    });
}

#[test]
fn an_empty_band_says_so_and_stays_put() {
    bench(&[], &[], |b| {
        b.play();
        b.until("seek", |b| !b.errors().is_empty());
        assert_eq!(b.errors(), ["No station found"]);
        let s = b.radio.state();
        assert_eq!((s.power, s.busy, s.khz), (Power::On, false, FIRST_KHZ));
        assert_eq!(b.air().at, units(FIRST_KHZ));
    });
}

#[test]
fn a_tuner_someone_else_has_leaves_it_off() {
    bench(&[95_000], &[], |b| {
        b.air().fail_open = true;
        b.plug(true);
        b.radio.toggle();
        b.until("failure", |b| !b.errors().is_empty());
        assert!(b.errors()[0].starts_with("The tuner did not come on"), "{:?}", b.errors());
        let s = b.radio.state();
        assert_eq!((s.power, s.busy), (Power::Off, false));
        assert!(b.sound.calls().is_empty());
    });
}

#[test]
fn no_sound_turns_it_off_again() {
    bench(&[95_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "95000")], |b| {
        *b.sound.refuse.borrow_mut() = Some("module-droid-fm did not load".into());
        b.plug(true);
        b.radio.toggle();
        b.until("refusal", |b| !b.errors().is_empty());
        assert_eq!(b.errors(), ["module-droid-fm did not load"]);
        assert_eq!(b.radio.state().power, Power::Off);
        assert_eq!(b.sound.calls(), ["start", "stop"]);
        b.until("tuner closed", |b| b.air().muted == Some(true));
    });
}

#[test]
fn headphones_out_turn_it_off() {
    bench(&[95_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "95000")], |b| {
        b.play();
        b.plug(false);
        assert_eq!(b.radio.state().power, Power::Off);
        assert!(b.errors()[0].starts_with("Headphones out"), "{:?}", b.errors());
        assert_eq!(b.sound.calls(), ["start", "stop"]);
        b.until("tuner closed", |b| b.air().muted == Some(true));
    });
}

#[test]
fn the_speaker_plays_and_gives_the_headphones_back() {
    bench(&[95_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "95000")], |b| {
        b.play();
        b.radio.set_speaker(true);
        assert_eq!(b.sound.active(), SPEAKER);
        b.radio.toggle();
        // what else plays goes where the user listens
        assert_eq!(b.sound.active(), WIRED[0]);
        assert_eq!(b.sound.calls(), ["start", &format!("port {SPEAKER}"), "stop", &format!("port {}", WIRED[0])]);
    });
}

#[test]
fn a_scan_with_the_radio_off_turns_it_on_and_plays_after() {
    // as Android's service does; the scan, not a seek, is the first play
    bench(&[88_000, 95_000, 102_000], &[], |b| {
        b.plug(true);
        assert!(b.radio.wants_scan());
        b.radio.scan();
        b.until("scan", |b| b.scan_done().is_some());
        assert_eq!(b.scan_done(), Some((3, false)));
        // the stations come from the keeper's thread, once it has them
        b.until("stations", |b| b.radio.stations().len() == 3);
        let found: Vec<u32> = b.radio.stations().iter().map(|s| s.khz).collect();
        assert_eq!(found, [88_000, 95_000, 102_000]);
        assert!(!b.radio.wants_scan());
        let s = b.radio.state();
        assert_eq!((s.power, s.busy, s.scan, s.khz), (Power::On, false, None, FIRST_KHZ));
        assert_eq!(b.air().at, units(FIRST_KHZ));
        assert_eq!(b.air().muted, Some(false));
        assert_eq!(b.sound.calls(), ["start"]);
    });
}

#[test]
fn stopping_the_radio_ends_its_scan() {
    bench(&[88_000, 95_000, 102_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "95000")], |b| {
        b.play();
        {
            // the tuner's thread held until the radio is stopped
            let _air = b.air();
            b.radio.scan();
            b.radio.power_down();
        }
        // off at once, its search with it
        let s = b.radio.state();
        assert_eq!((s.power, s.busy, s.scan), (Power::Off, false, None));
        // on again: the tuner's thread is through with the scan before
        // it powers up, and its end is not the new radio's
        b.play();
        assert_eq!(b.scan_done(), None);
        assert!(b.errors().is_empty(), "{:?}", b.errors());
        assert_eq!(b.radio.state().scan, None);
    });
}

#[test]
fn steps_and_seeks_wait_for_the_radio() {
    bench(&[95_000, 102_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "102000")], |b| {
        b.plug(true);
        b.radio.seek(true);
        b.radio.step(false);
        let s = b.radio.state();
        assert_eq!((s.power, s.busy, s.khz), (Power::Off, false, 102_000));
        assert_eq!(b.air().opens, 0);
    });
}

#[test]
fn pulseaudio_gone_takes_the_speaker_too() {
    bench(&[95_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "95000")], |b| {
        b.play();
        b.radio.set_speaker(true);
        b.sound.lose();
        b.until("loss", |b| b.radio.state().power == Power::Off);
        let s = b.radio.state();
        assert_eq!((s.headphones, s.speaker), (false, false));
        assert_eq!(b.errors(), ["PulseAudio went away"]);
    });
}

#[test]
fn a_scan_while_playing_comes_back_to_the_station() {
    bench(&[88_000, 95_000, 102_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "95000")], |b| {
        b.play();
        b.radio.scan();
        b.until("scan", |b| b.scan_done().is_some());
        assert_eq!(b.scan_done(), Some((3, false)));
        let s = b.radio.state();
        assert_eq!((s.power, s.busy, s.khz), (Power::On, false, 95_000));
        assert_eq!(b.air().at, units(95_000));
        assert_eq!(b.air().muted, Some(false));
    });
}

#[test]
fn a_favorite_keeps_its_star_on_an_alternative_frequency() {
    bench(&[95_000, 101_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "95000")], |b| {
        b.play();
        b.air().rds = ps_groups(0x7201, b"RADIO 1 ");
        b.until("name", |b| b.radio.state().title == "RADIO 1");
        b.radio.toggle_favorite();
        b.until("star", |b| b.radio.state().favorite);

        // the driver follows the station to its AF by itself
        b.air().at = units(101_000);
        b.until("move", |b| b.radio.state().khz == 101_000);
        // name and star at once, the keeper's answer after
        let s = b.radio.state();
        assert_eq!((s.title.as_str(), s.favorite), ("RADIO 1", true));
        b.until("kept", |b| b.radio.is_favorite(101_000));
        assert_eq!(b.radio.favorites().len(), 1);
    });
}

#[test]
fn a_region_takes_the_radio_onto_its_band() {
    // Japan's band ends at 95.0
    bench(&[95_000, 100_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "100000")], |b| {
        b.play();
        b.radio.set_region(Region::Japan);
        b.until("band", |b| {
            let s = b.radio.state();
            s.power == Power::On && !s.busy
        });
        let s = b.radio.state();
        assert_eq!((s.region, s.khz), (Region::Japan, 95_000));
        assert_eq!(b.air().at, units(95_000));
        assert_eq!(b.sound.calls(), ["start", "stop", "start"]);
    });
}

#[test]
fn a_scan_stopped_before_the_radio_is_on_leaves_it_playing_there() {
    // as Android's back from its list: no scan, and no first play's seek
    bench(&[88_000, 95_000, 102_000], &[], |b| {
        b.plug(true);
        b.radio.scan();
        b.radio.stop_scan();
        b.until("power", |b| {
            let s = b.radio.state();
            s.power == Power::On && !s.busy
        });
        let s = b.radio.state();
        assert_eq!((s.scan, s.khz), (None, FIRST_KHZ));
        assert_eq!(b.scan_done(), None);
        assert_eq!(b.air().at, units(FIRST_KHZ));
    });
}

#[test]
fn a_scan_does_not_count_as_the_first_play() {
    bench(&[88_000, 95_000, 102_000], &[], |b| {
        b.plug(true);
        b.radio.scan();
        b.until("scan", |b| b.scan_done().is_some());
        b.radio.power_down();
        // the first play proper, its button, still seeks down from where
        // it is
        b.radio.toggle();
        b.until("station", |b| b.radio.state().khz == 95_000);
        assert_eq!(b.air().at, units(95_000));
    });
}

#[test]
fn closing_turns_it_off_and_lets_its_sound_settle() {
    bench(&[95_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "95000")], |b| {
        b.play();
        let closed = Rc::new(std::cell::Cell::new(false));
        let c = closed.clone();
        b.radio.clone().close(move || c.set(true));
        assert_eq!(b.radio.state().power, Power::Off);
        b.until("closed", |_| closed.get());
        assert_eq!(b.sound.calls(), ["start", "stop", "settle"]);
    });
}

#[test]
fn a_station_tapped_with_the_radio_off_plays_itself() {
    // never played: the first play's seek is its button's, not a station's
    bench(&[95_000, 102_000], &[], |b| {
        b.plug(true);
        b.radio.tune(102_000);
        b.until("power", |b| {
            let s = b.radio.state();
            s.power == Power::On && !s.busy
        });
        assert_eq!(b.radio.state().khz, 102_000);
        assert_eq!(b.air().at, units(102_000));
    });
}

#[test]
fn a_closed_radio_is_gone_before_the_app_is_let_go() {
    let ctx = glib::MainContext::new();
    ctx.with_thread_default(|| {
        let (radio, sound, air) = rig(&[95_000], &[(KEY_PLAYED, "1"), (KEY_FREQUENCY, "95000")]);
        let end = Instant::now() + Duration::from_secs(5);
        let turn = |what: &str, done: &dyn Fn() -> bool| {
            while !done() {
                assert!(Instant::now() < end, "no {what}");
                if !ctx.iteration(false) {
                    std::thread::sleep(Duration::from_millis(1));
                }
            }
        };
        sound.plug(true);
        turn("jack", &|| radio.state().headphones);
        radio.toggle();
        turn("power", &|| radio.state().power == Power::On && !radio.state().busy);

        let weak = Rc::downgrade(&radio);
        let gone_first = Rc::new(std::cell::Cell::new(None));
        let g = gone_first.clone();
        radio.close(move || g.set(Some(weak.upgrade().is_none())));
        turn("let go", &|| gone_first.get().is_some());
        // nothing held on to it: the radio was dropped, then the app let go
        assert_eq!(gone_first.get(), Some(true));
        // and with it its tuner's thread, which closes the tuner as it ends
        turn("tuner closed", &|| air.lock().unwrap().muted == Some(true));
        assert_eq!(sound.calls(), ["start", "stop", "settle"]);
    })
    .unwrap();
}
