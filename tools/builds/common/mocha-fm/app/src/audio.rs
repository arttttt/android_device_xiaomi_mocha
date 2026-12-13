//! FM's sound, in PulseAudio: the tuner's I2S goes into the codec, and the
//! audio HAL routes it to the speaker or headphones as a patch, with no
//! samples copied, as Android plays FM. `module-droid-fm` makes that patch
//! on the HAL `module-droid-card` has open, and stands for the radio among
//! PulseAudio's streams: the sink's volume and mute are the radio's, and
//! the sink's active port is where it plays. `gain=tuner-millibels` gives
//! the volume as this HAL takes it, on the tuner's port, in millibels.
//!
//! The droid sink's ports also say where headphones are: the jack's switch
//! makes them available or not. Headphones are the radio's antenna.
//!
//! Everything here runs in the app's main loop: libpulse is driven by GLib.

use std::cell::{Cell, RefCell};
use std::rc::{Rc, Weak};
use std::time::Duration;

use fm_core::route::Port;
use gtk::glib;
use libpulse_binding as pulse;
use libpulse_glib_binding::Mainloop;
use pulse::callbacks::ListResult;
use pulse::context::subscribe::{Facility, InterestMaskSet};
use pulse::context::{Context, FlagSet, State};
use pulse::def::PortAvailable;
use pulse::proplist::{Proplist, properties};

const FM_MODULE: &str = "module-droid-fm";
const INVALID_INDEX: u32 = u32::MAX;
/// How long the window's going waits on PulseAudio
const SETTLE_AT_MOST: Duration = Duration::from_secs(1);

/// The droid sink, as far as FM cares
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Sink {
    pub name: String,
    pub ports: Vec<Port>,
    pub active: Option<String>,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum AudioEvent {
    /// The droid sink as it is now
    Sink(Sink),
    /// PulseAudio went away
    Lost(String),
}

pub struct Audio {
    inner: Rc<Inner>,
}

struct Inner {
    // Fields go in the order they are declared: the context before the main
    // loop it runs on.
    context: RefCell<Context>,
    _mainloop: Mainloop,
    sink: RefCell<Option<Sink>>,
    /// The FM module, while it is loaded
    module: Cell<Option<u32>>,
    /// The start the sound is for: a start or stop since makes the answers
    /// still on their way to an earlier one stale
    generation: Cell<u64>,
    events: async_channel::Sender<AudioEvent>,
}

impl Audio {
    pub fn new(app_id: &str, events: async_channel::Sender<AudioEvent>) -> Result<Audio, String> {
        let mainloop = Mainloop::new(None).ok_or("no main loop for PulseAudio")?;
        let mut props = Proplist::new().ok_or("no property list")?;
        let _ = props.set_str(properties::APPLICATION_NAME, "FM Radio");
        let _ = props.set_str(properties::APPLICATION_ID, app_id);
        let _ = props.set_str(properties::APPLICATION_ICON_NAME, app_id);
        let context = Context::new_with_proplist(&mainloop, "FM Radio", &props)
            .ok_or("no PulseAudio context")?;

        let inner = Rc::new(Inner {
            context: RefCell::new(context),
            _mainloop: mainloop,
            sink: RefCell::new(None),
            module: Cell::new(None),
            generation: Cell::new(0),
            events,
        });

        let weak = Rc::downgrade(&inner);
        inner.context.borrow_mut().set_state_callback(Some(Box::new(move || {
            if let Some(inner) = weak.upgrade() {
                Inner::state_changed(&inner);
            }
        })));
        // NOFAIL: at login PulseAudio may come up after the app
        inner
            .context
            .borrow_mut()
            .connect(None, FlagSet::NOFAIL, None)
            .map_err(|e| format!("PulseAudio: {e}"))?;
        Ok(Audio { inner })
    }
}

/// FM's sound as the radio needs it: PulseAudio's, or a test's
pub trait Sound {
    /// The droid sink, once it is known
    fn sink(&self) -> Option<Sink>;
    /// The radio's sound on; done says how it went
    fn start_fm(&self, done: Box<dyn FnOnce(Result<(), String>)>);
    /// The radio's sound off
    fn stop_fm(&self);
    /// The droid sink's active port: where FM, and everything else, plays
    fn set_port(&self, port: &str);
    /// done once what was sent has got to PulseAudio, the module's unload
    /// above all, or after a second if it does not answer
    fn settle(&self, done: Box<dyn FnOnce()>);
}

impl Sound for Audio {
    fn sink(&self) -> Option<Sink> {
        self.inner.sink.borrow().clone()
    }

    /// The module loaded on the droid sink, after any left loaded by an app
    /// that died (it loads once)
    fn start_fm(&self, done: Box<dyn FnOnce(Result<(), String>)>) {
        let generation = self.inner.next_generation();
        let Some(sink) = self.sink() else {
            done(Err("PulseAudio has no audio HAL sink".into()));
            return;
        };
        if self.inner.module.get().is_some() {
            done(Ok(()));
            return;
        }
        let weak = Rc::downgrade(&self.inner);
        let mut done = Some(done);
        let mut stale = Vec::new();
        let ctx = self.inner.context.borrow();
        ctx.introspect().get_module_info_list(move |r| match r {
            ListResult::Item(m) => {
                if m.name.as_deref() == Some(FM_MODULE) {
                    stale.push(m.index);
                }
            }
            ListResult::End => {
                let (Some(inner), Some(done)) = (weak.upgrade(), done.take()) else { return };
                if inner.generation.get() == generation {
                    Inner::load(&inner, generation, &sink.name, std::mem::take(&mut stale), done);
                }
            }
            // without the list, a module left loaded would stop the load
            ListResult::Error => {
                let (Some(inner), Some(done)) = (weak.upgrade(), done.take()) else { return };
                if inner.generation.get() == generation {
                    done(Err("PulseAudio would not list its modules".into()));
                }
            }
        });
    }

    /// The patch goes with the module. A load still on its way is unloaded
    /// as it comes.
    fn stop_fm(&self) {
        self.inner.next_generation();
        if let Some(index) = self.inner.module.take() {
            self.inner.context.borrow().introspect().unload_module(index, |_| {});
        }
    }

    fn set_port(&self, port: &str) {
        let Some(sink) = self.sink() else { return };
        self.inner
            .context
            .borrow()
            .introspect()
            .set_sink_port_by_name(&sink.name, port, None);
    }

    fn settle(&self, done: Box<dyn FnOnce()>) {
        // whichever comes first: PulseAudio's answer, or the second
        let done = Rc::new(RefCell::new(Some(done)));
        let finish = move || {
            if let Some(done) = done.borrow_mut().take() {
                done();
            }
        };
        let answered = finish.clone();
        let drain = self.inner.context.borrow_mut().drain(answered);
        if drain.is_none() {
            // nothing on its way
            finish();
            return;
        }
        glib::timeout_add_local_once(SETTLE_AT_MOST, finish);
    }
}

impl Drop for Audio {
    /// The connection closed: what was still on its way is lost, so the
    /// radio settles its sound first (Radio::close). Nothing here waits,
    /// dropped as it is from the window's going
    fn drop(&mut self) {
        self.stop_fm();
        self.inner.context.borrow_mut().disconnect();
    }
}

impl Inner {
    fn next_generation(&self) -> u64 {
        let generation = self.generation.get() + 1;
        self.generation.set(generation);
        generation
    }

    fn emit(&self, event: AudioEvent) {
        let _ = self.events.try_send(event);
    }

    /// Called from within libpulse, also while connect() holds the context:
    /// only looked at once it is free
    fn state_changed(inner: &Rc<Inner>) {
        let Ok(ctx) = inner.context.try_borrow() else { return };
        match ctx.get_state() {
            State::Ready => {
                drop(ctx);
                Inner::watch(inner);
            }
            State::Failed | State::Terminated => {
                inner.module.set(None);
                inner.emit(AudioEvent::Lost("PulseAudio went away".into()));
            }
            _ => {}
        }
    }

    /// The sinks, now and as they change
    fn watch(inner: &Rc<Inner>) {
        let weak = Rc::downgrade(inner);
        let mut ctx = inner.context.borrow_mut();
        ctx.set_subscribe_callback(Some(Box::new(move |facility, _, _| {
            if matches!(facility, Some(Facility::Sink) | Some(Facility::Server))
                && let Some(inner) = weak.upgrade()
            {
                Inner::refresh(&inner);
            }
        })));
        ctx.subscribe(InterestMaskSet::SINK | InterestMaskSet::SERVER, |_| {});
        drop(ctx);
        Inner::refresh(inner);
    }

    /// The droid sink: the primary output of the audio HAL, the one the FM
    /// patch is made on
    fn refresh(inner: &Rc<Inner>) {
        let weak: Weak<Inner> = Rc::downgrade(inner);
        let mut found: Option<Sink> = None;
        inner.context.borrow().introspect().get_sink_info_list(move |r| match r {
            ListResult::Item(info) => {
                let primary = info.proplist.get_str("droid.output.primary").as_deref() == Some("true");
                if found.is_none() && primary {
                    found = Some(Sink {
                        name: info.name.as_deref().unwrap_or_default().to_string(),
                        ports: info
                            .ports
                            .iter()
                            .map(|p| Port {
                                name: p.name.as_deref().unwrap_or_default().to_string(),
                                available: p.available == PortAvailable::Yes,
                            })
                            .collect(),
                        active: info.active_port.as_ref().and_then(|p| p.name.as_deref().map(str::to_string)),
                    });
                }
            }
            ListResult::End => {
                let Some(inner) = weak.upgrade() else { return };
                let sink = found.take().unwrap_or_default();
                if inner.sink.borrow().as_ref() != Some(&sink) {
                    *inner.sink.borrow_mut() = (!sink.name.is_empty()).then(|| sink.clone());
                    inner.emit(AudioEvent::Sink(sink));
                }
            }
            ListResult::Error => {}
        });
    }

    fn load(
        inner: &Rc<Inner>,
        generation: u64,
        sink: &str,
        stale: Vec<u32>,
        done: Box<dyn FnOnce(Result<(), String>)>,
    ) {
        let ctx = inner.context.borrow();
        let mut introspect = ctx.introspect();
        for index in stale {
            introspect.unload_module(index, |_| {});
        }
        let weak = Rc::downgrade(inner);
        let mut done = Some(done);
        let args = format!("sink={sink} gain=tuner-millibels");
        introspect.load_module(FM_MODULE, &args, move |index| {
            let (Some(done), Some(inner)) = (done.take(), weak.upgrade()) else { return };
            if inner.generation.get() != generation {
                // stopped since, or started again: not this load's to keep
                if index != INVALID_INDEX {
                    inner.context.borrow().introspect().unload_module(index, |_| {});
                }
                return;
            }
            if index == INVALID_INDEX {
                done(Err(format!("PulseAudio would not load {FM_MODULE}")));
                return;
            }
            inner.module.set(Some(index));
            done(Ok(()));
        });
    }
}
