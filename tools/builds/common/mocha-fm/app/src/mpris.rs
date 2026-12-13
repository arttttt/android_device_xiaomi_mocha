//! The radio as a media player on the session bus (MPRIS 2): what Phosh's
//! lock screen and quick settings, Plasma's media applet and GNOME's
//! notification list show and control, as Android's notification does with
//! previous, stop and next. Next and previous seek; play and pause turn the
//! radio on and off.

use std::cell::RefCell;
use std::collections::HashMap;
use std::rc::Rc;

use gtk::gio;
use gtk::glib::{self, Variant};
use gtk::prelude::*;

use crate::radio::{Power, Radio, State};

const NAME: &str = "org.mpris.MediaPlayer2.MochaFm";
const PATH: &str = "/org/mpris/MediaPlayer2";
const ROOT: &str = "org.mpris.MediaPlayer2";
const PLAYER: &str = "org.mpris.MediaPlayer2.Player";

const XML: &str = r#"
<node>
  <interface name="org.mpris.MediaPlayer2">
    <method name="Raise"/>
    <method name="Quit"/>
    <property name="CanQuit" type="b" access="read"/>
    <property name="CanRaise" type="b" access="read"/>
    <property name="HasTrackList" type="b" access="read"/>
    <property name="Identity" type="s" access="read"/>
    <property name="DesktopEntry" type="s" access="read"/>
    <property name="SupportedUriSchemes" type="as" access="read"/>
    <property name="SupportedMimeTypes" type="as" access="read"/>
  </interface>
  <interface name="org.mpris.MediaPlayer2.Player">
    <method name="Next"/>
    <method name="Previous"/>
    <method name="Pause"/>
    <method name="PlayPause"/>
    <method name="Stop"/>
    <method name="Play"/>
    <method name="Seek"><arg direction="in" name="Offset" type="x"/></method>
    <method name="SetPosition">
      <arg direction="in" name="TrackId" type="o"/>
      <arg direction="in" name="Position" type="x"/>
    </method>
    <method name="OpenUri"><arg direction="in" name="Uri" type="s"/></method>
    <signal name="Seeked"><arg name="Position" type="x"/></signal>
    <property name="PlaybackStatus" type="s" access="read"/>
    <property name="Rate" type="d" access="read"/>
    <property name="Metadata" type="a{sv}" access="read"/>
    <property name="Volume" type="d" access="read"/>
    <property name="Position" type="x" access="read"/>
    <property name="MinimumRate" type="d" access="read"/>
    <property name="MaximumRate" type="d" access="read"/>
    <property name="CanGoNext" type="b" access="read"/>
    <property name="CanGoPrevious" type="b" access="read"/>
    <property name="CanPlay" type="b" access="read"/>
    <property name="CanPause" type="b" access="read"/>
    <property name="CanSeek" type="b" access="read"/>
    <property name="CanControl" type="b" access="read"/>
  </interface>
</node>
"#;

/// The player's window and the app, for Raise and Quit
pub struct Hooks {
    pub raise: Box<dyn Fn()>,
    pub quit: Box<dyn Fn()>,
}

pub struct Mpris {
    connection: gio::DBusConnection,
    registrations: Vec<gio::RegistrationId>,
    owner: Option<gio::OwnerId>,
    /// What watchers were last told: the signal's strength and the like
    /// change the radio's state twice a second, and the player's not
    told: RefCell<HashMap<&'static str, Variant>>,
}

/// The player's properties that change
const CHANGING: [&str; 6] = ["PlaybackStatus", "Metadata", "CanGoNext", "CanGoPrevious", "CanPlay", "CanPause"];

fn playback_status(s: &State) -> &'static str {
    if s.power == Power::Off { "Stopped" } else { "Playing" }
}

fn metadata(s: &State) -> Variant {
    let mut m: HashMap<&str, Variant> = HashMap::new();
    let track = format!("/io/github/arttttt/MochaFm/station/{}", s.khz);
    if let Ok(path) = glib::variant::ObjectPath::try_from(track) {
        m.insert("mpris:trackid", path.to_variant());
    }
    m.insert("xesam:title", s.display_title().to_variant());
    let frequency = format!("{} MHz", fm_core::format_mhz(s.khz));
    let artist = if !s.text.is_empty() {
        s.text.clone()
    } else if !s.title.is_empty() {
        frequency
    } else {
        "FM Radio".into()
    };
    m.insert("xesam:artist", vec![artist].to_variant());
    m.to_variant()
}

fn player_property(s: &State, name: &str) -> Option<Variant> {
    Some(match name {
        "PlaybackStatus" => playback_status(s).to_variant(),
        "Rate" | "MinimumRate" | "MaximumRate" | "Volume" => 1.0f64.to_variant(),
        "Metadata" => metadata(s),
        "Position" => 0i64.to_variant(),
        "CanGoNext" | "CanGoPrevious" => (s.power == Power::On && !s.busy).to_variant(),
        "CanPlay" => (s.headphones && !s.busy).to_variant(),
        "CanPause" => (s.power != Power::Off).to_variant(),
        "CanSeek" => false.to_variant(),
        "CanControl" => true.to_variant(),
        _ => return None,
    })
}

fn root_property(name: &str) -> Option<Variant> {
    Some(match name {
        "CanQuit" | "CanRaise" => true.to_variant(),
        "HasTrackList" => false.to_variant(),
        "Identity" => "FM Radio".to_variant(),
        "DesktopEntry" => crate::APP_ID.to_variant(),
        "SupportedUriSchemes" | "SupportedMimeTypes" => Vec::<String>::new().to_variant(),
        _ => return None,
    })
}

impl Mpris {
    pub fn new(connection: &gio::DBusConnection, radio: &Rc<Radio>, hooks: Hooks) -> Result<Mpris, glib::Error> {
        let node = gio::DBusNodeInfo::for_xml(XML)?;
        let hooks = Rc::new(hooks);
        let mut registrations = Vec::new();

        let root = node.lookup_interface(ROOT).expect("the root interface");
        let h = hooks.clone();
        registrations.push(
            connection
                .register_object(PATH, &root)
                .method_call(move |_, _, _, _, method, _, invocation| {
                    match method {
                        "Raise" => (h.raise)(),
                        "Quit" => (h.quit)(),
                        _ => {}
                    }
                    invocation.return_value(None);
                })
                .property(|_, _, _, _, name| root_property(name).unwrap_or_else(|| false.to_variant()))
                .build()?,
        );

        let player = node.lookup_interface(PLAYER).expect("the player interface");
        let (r1, r2) = (Rc::downgrade(radio), Rc::downgrade(radio));
        registrations.push(
            connection
                .register_object(PATH, &player)
                .method_call(move |_, _, _, _, method, _, invocation| {
                    if let Some(radio) = r1.upgrade() {
                        match method {
                            "Next" => radio.seek(true),
                            "Previous" => radio.seek(false),
                            "Play" => radio.power_up(),
                            "Pause" | "Stop" => radio.power_down(),
                            "PlayPause" => radio.toggle(),
                            _ => {}
                        }
                    }
                    invocation.return_value(None);
                })
                .property(move |_, _, _, _, name| {
                    let state = r2.upgrade().map(|r| r.state());
                    state
                        .and_then(|s| player_property(&s, name))
                        .unwrap_or_else(|| false.to_variant())
                })
                .build()?,
        );

        let owner = gio::bus_own_name_on_connection(
            connection,
            NAME,
            gio::BusNameOwnerFlags::NONE,
            |_, _| {},
            |_, _| {},
        );
        Ok(Mpris {
            connection: connection.clone(),
            registrations,
            owner: Some(owner),
            told: RefCell::new(HashMap::new()),
        })
    }

    /// What changed of the player, to whoever watches it
    pub fn changed(&self, state: &State) {
        let mut props: HashMap<&str, Variant> = HashMap::new();
        let mut told = self.told.borrow_mut();
        for name in CHANGING {
            if let Some(v) = player_property(state, name)
                && told.get(name) != Some(&v)
            {
                told.insert(name, v.clone());
                props.insert(name, v);
            }
        }
        if props.is_empty() {
            return;
        }
        let args = (PLAYER, props, Vec::<String>::new()).to_variant();
        let _ = self.connection.emit_signal(
            None,
            PATH,
            "org.freedesktop.DBus.Properties",
            "PropertiesChanged",
            Some(&args),
        );
    }
}

impl Drop for Mpris {
    fn drop(&mut self) {
        if let Some(owner) = self.owner.take() {
            gio::bus_unown_name(owner);
        }
        for r in self.registrations.drain(..) {
            let _ = self.connection.unregister_object(r);
        }
    }
}
