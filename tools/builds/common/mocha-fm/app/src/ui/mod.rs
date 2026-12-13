//! The window: the radio's page and the station list, its menu (the
//! region, about), and what the app does as the radio comes on and goes
//! off -- the system kept from suspending, the window closed but the radio
//! playing on, as Android's service plays on with the app gone, controlled
//! from MPRIS until it is stopped.

mod diff;
mod main_page;
mod station_grid;
mod stations_page;

use std::cell::{Cell, RefCell};
use std::rc::Rc;

use adw::prelude::*;
use fm_core::region::Region;
use gtk::{gdk, gio, glib};

use crate::APP_ID;
use crate::mpris::{Hooks, Mpris};
use crate::radio::{Change, Power, Radio};

pub fn load_css() {
    let provider = gtk::CssProvider::new();
    provider.load_from_string(include_str!("../../../data/style.css"));
    if let Some(display) = gdk::Display::default() {
        gtk::style_context_add_provider_for_display(
            &display,
            &provider,
            gtk::STYLE_PROVIDER_PRIORITY_APPLICATION,
        );
    }
}

pub fn activate(app: &adw::Application) {
    if let Some(window) = app.active_window() {
        window.present();
        return;
    }
    gtk::Window::set_default_icon_name(APP_ID);

    let window = adw::ApplicationWindow::builder()
        .application(app)
        .title("FM Radio")
        .default_width(480)
        .default_height(820)
        .width_request(360)
        .height_request(294)
        .build();

    let radio = match Radio::new(APP_ID) {
        Ok(radio) => radio,
        Err(e) => {
            let page = adw::StatusPage::builder()
                .icon_name("dialog-error-symbolic")
                .title("The Radio Did Not Start")
                .description(e.as_str())
                .build();
            let view = adw::ToolbarView::new();
            view.add_top_bar(&adw::HeaderBar::new());
            view.set_content(Some(&page));
            window.set_content(Some(&view));
            window.present();
            return;
        }
    };

    let toasts = adw::ToastOverlay::new();
    let nav = adw::NavigationView::new();
    let stations = stations_page::StationsPage::new(&radio);
    let main = main_page::MainPage::new(&radio, &nav, &stations.page, &menu());
    nav.add(&main.page);
    nav.add(&stations.page);
    toasts.set_child(Some(&nav));
    window.set_content(Some(&toasts));

    add_actions(&window, &radio);

    // The radio is the window's, everything else holding it weakly: it
    // goes off and goes with the window, its tuner closed, its sound off.
    let hidden = Rc::new(Cell::new(false));
    {
        let owned = RefCell::new(Some(radio.clone()));
        let hidden = hidden.clone();
        let app = app.downgrade();
        window.connect_destroy(move |_| {
            hidden.set(false);
            if let Some(radio) = owned.take() {
                // the app lives on until the radio's sound is off for sure
                let hold = app.upgrade().map(|app| app.hold());
                radio.close(move || drop(hold));
            }
        });
    }

    // closed while it plays: the window goes, the radio plays on
    {
        let radio = Rc::downgrade(&radio);
        let hidden = hidden.clone();
        window.connect_close_request(move |w| {
            let on = radio.upgrade().is_some_and(|r| r.state().power != Power::Off);
            if on {
                w.set_visible(false);
                hidden.set(true);
                glib::Propagation::Stop
            } else {
                glib::Propagation::Proceed
            }
        });
    }

    let mpris = app.dbus_connection().and_then(|connection| {
        let (w, w2) = (window.downgrade(), window.downgrade());
        let hooks = Hooks {
            raise: Box::new(move || {
                if let Some(w) = w.upgrade() {
                    w.present();
                }
            }),
            // the window, and with it the radio, the app's last: once the
            // call is answered, not from in it, as the window's going
            // takes MPRIS with it
            quit: Box::new(move || {
                let w2 = w2.clone();
                glib::idle_add_local_once(move || {
                    if let Some(w) = w2.upgrade() {
                        w.destroy();
                    }
                });
            }),
        };
        Mpris::new(&connection, &radio, hooks)
            .inspect_err(|e| glib::g_warning!("mocha-fm", "MPRIS: {e}"))
            .ok()
    });

    let inhibit = Cell::new(None::<u32>);
    let w = window.downgrade();
    let a = app.downgrade();
    let t = toasts.downgrade();
    let r = Rc::downgrade(&radio);
    radio.connect(move |change| {
        let (Some(window), Some(app), Some(toasts), Some(radio)) = (w.upgrade(), a.upgrade(), t.upgrade(), r.upgrade())
        else {
            return;
        };
        match change {
            Change::State => {
                let state = radio.state();
                let on = state.power != Power::Off;
                match (on, inhibit.get()) {
                    (true, None) => inhibit.set(Some(app.inhibit(
                        Some(&window),
                        gtk::ApplicationInhibitFlags::SUSPEND,
                        Some("The radio is playing"),
                    ))),
                    (false, Some(cookie)) => {
                        app.uninhibit(cookie);
                        inhibit.set(None);
                    }
                    _ => {}
                }
                if let Some(mpris) = &mpris {
                    mpris.changed(&state);
                }
                // stopped from MPRIS, its window gone: the app goes too
                if !on && hidden.get() && !window.is_visible() {
                    window.close();
                }
            }
            Change::Error(message) => toasts.add_toast(adw::Toast::new(message)),
            Change::ScanDone { found, cancelled } => {
                let text = match (found, cancelled) {
                    (0, false) => "No stations found".to_string(),
                    (1, false) => "1 station found".to_string(),
                    (n, false) => format!("{n} stations found"),
                    (n, true) => format!("Search stopped: {n} found"),
                };
                toasts.add_toast(adw::Toast::new(&text));
            }
            Change::Stations => {}
        }
    });

    window.present();
}

/// The main menu: the region's band, and about
fn menu() -> gio::Menu {
    let regions = gio::Menu::new();
    for (region, label) in [
        (Region::World, "Most of the World"),
        (Region::Americas, "Americas, Korea, Philippines"),
        (Region::Japan, "Japan"),
    ] {
        let item = gio::MenuItem::new(Some(label), None);
        item.set_action_and_target_value(Some("win.region"), Some(&region.id().to_variant()));
        regions.append_item(&item);
    }
    let menu = gio::Menu::new();
    menu.append_submenu(Some("_Region"), &regions);
    let about = gio::Menu::new();
    about.append(Some("_About FM Radio"), Some("win.about"));
    menu.append_section(None, &about);
    menu
}

fn add_actions(window: &adw::ApplicationWindow, radio: &Rc<Radio>) {
    let region = gio::SimpleAction::new_stateful(
        "region",
        Some(glib::VariantTy::STRING),
        &radio.state().region.id().to_variant(),
    );
    let r = Rc::downgrade(radio);
    region.connect_activate(move |action, target| {
        let (Some(radio), Some(id)) = (r.upgrade(), target.and_then(|t| t.str())) else { return };
        if let Some(region) = Region::from_id(id) {
            radio.set_region(region);
            action.set_state(&radio.state().region.id().to_variant());
        }
    });
    window.add_action(&region);

    let rename = gio::SimpleAction::new("rename", Some(glib::VariantTy::UINT32));
    let r = Rc::downgrade(radio);
    let w = window.downgrade();
    rename.connect_activate(move |_, target| {
        let (Some(radio), Some(window), Some(khz)) = (r.upgrade(), w.upgrade(), target.and_then(|t| t.get::<u32>()))
        else {
            return;
        };
        rename_dialog(&window, &radio, khz);
    });
    window.add_action(&rename);

    let unfavorite = gio::SimpleAction::new("unfavorite", Some(glib::VariantTy::UINT32));
    let r = Rc::downgrade(radio);
    unfavorite.connect_activate(move |_, target| {
        if let (Some(radio), Some(khz)) = (r.upgrade(), target.and_then(|t| t.get::<u32>())) {
            radio.set_favorite(khz, false);
        }
    });
    window.add_action(&unfavorite);

    let about = gio::SimpleAction::new("about", None);
    let w = window.downgrade();
    about.connect_activate(move |_, _| {
        let Some(window) = w.upgrade() else { return };
        adw::AboutDialog::builder()
            .application_name("FM Radio")
            .application_icon(APP_ID)
            .version(env!("CARGO_PKG_VERSION"))
            .comments("FM radio for the Xiaomi Mi Pad's tuner")
            .website("https://github.com/arttttt/android_device_xiaomi_mocha")
            .license_type(gtk::License::MitX11)
            .build()
            .present(Some(&window));
    });
    window.add_action(&about);
}

/// The user's name for a station; an empty one gives it back its own
fn rename_dialog(window: &adw::ApplicationWindow, radio: &Rc<Radio>, khz: u32) {
    let station = radio.station(khz).unwrap_or_default();
    let dialog = adw::AlertDialog::new(
        Some("Rename Station"),
        Some(&format!("{} MHz", fm_core::format_mhz(khz))),
    );
    dialog.add_responses(&[("cancel", "_Cancel"), ("save", "_Save")]);
    dialog.set_response_appearance("save", adw::ResponseAppearance::Suggested);
    dialog.set_default_response(Some("save"));
    dialog.set_close_response("cancel");

    let entry = gtk::Entry::builder()
        .text(station.title())
        .placeholder_text(station.ps.as_str())
        .activates_default(true)
        .build();
    dialog.set_extra_child(Some(&entry));

    let r = Rc::downgrade(radio);
    dialog.connect_response(Some("save"), move |_, _| {
        if let Some(radio) = r.upgrade() {
            radio.rename(khz, entry.text().as_str());
        }
    });
    dialog.present(Some(window));
}
