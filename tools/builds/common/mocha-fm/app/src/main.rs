//! FM radio for the Xiaomi Mi Pad's tuner, as its Android app has it: a
//! big frequency, the station's name and text, seeks and steps, favorites
//! and a station list with a scan, in GTK 4 and libadwaita, for Phosh,
//! GNOME, Plasma and any Linux desktop on the tablet.

mod audio;
mod mpris;
mod radio;
mod ui;

use adw::prelude::*;

pub const APP_ID: &str = "io.github.arttttt.MochaFm";

fn main() -> gtk::glib::ExitCode {
    gtk::glib::set_application_name("FM Radio");
    let app = adw::Application::builder().application_id(APP_ID).build();
    app.connect_startup(|_| ui::load_css());
    app.connect_activate(ui::activate);
    app.run()
}
