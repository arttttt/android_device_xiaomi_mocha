//! The station list, as the Android app's: every station known, by
//! frequency, with its name and radio text and a star; the one playing
//! marked; a scan of the band that fills the list as it goes. The first
//! time the list is opened, or whenever it is empty, it scans by itself.

use std::cell::RefCell;
use std::rc::Rc;

use adw::prelude::*;
use fm_core::format_mhz;
use fm_core::stations::Station;
use gtk::glib;

use crate::radio::{Change, Radio, State};

pub struct StationsPage {
    pub page: adw::NavigationPage,
}

struct Widgets {
    refresh: gtk::Button,
    bar: gtk::Revealer,
    progress: gtk::Label,
    stack: gtk::Stack,
    search: gtk::Button,
    list: gtk::ListBox,
    /// The row playing, to scroll to when the page opens
    current: RefCell<Option<adw::ActionRow>>,
}

impl StationsPage {
    pub fn new(radio: &Rc<Radio>) -> Self {
        let refresh = gtk::Button::builder()
            .icon_name("view-refresh-symbolic")
            .tooltip_text("Search for Stations")
            .build();
        let header = adw::HeaderBar::new();
        header.pack_end(&refresh);

        // the scan as it goes
        let spinner = adw::Spinner::new();
        let progress = gtk::Label::builder().xalign(0.0).hexpand(true).build();
        let stop = gtk::Button::builder().label("_Stop").use_underline(true).build();
        let scan_box = gtk::Box::builder()
            .spacing(12)
            .margin_top(6)
            .margin_bottom(6)
            .margin_start(12)
            .margin_end(12)
            .build();
        scan_box.append(&spinner);
        scan_box.append(&progress);
        scan_box.append(&stop);
        let bar = gtk::Revealer::builder().child(&scan_box).build();

        let search = gtk::Button::builder()
            .label("_Search")
            .use_underline(true)
            .halign(gtk::Align::Center)
            .css_classes(["pill", "suggested-action"])
            .build();
        let empty = adw::StatusPage::builder()
            .icon_name("audio-x-generic-symbolic")
            .title("No Stations")
            .description("Search the band for the stations that can be heard here")
            .child(&search)
            .build();

        let list = gtk::ListBox::builder()
            .selection_mode(gtk::SelectionMode::None)
            .css_classes(["boxed-list"])
            .valign(gtk::Align::Start)
            .margin_top(12)
            .margin_bottom(24)
            .margin_start(12)
            .margin_end(12)
            .build();
        let clamp = adw::Clamp::builder().maximum_size(640).child(&list).build();
        let scrolled = gtk::ScrolledWindow::builder()
            .hscrollbar_policy(gtk::PolicyType::Never)
            .vexpand(true)
            .child(&clamp)
            .build();

        let stack = gtk::Stack::new();
        stack.add_named(&empty, Some("empty"));
        stack.add_named(&scrolled, Some("list"));

        let content = gtk::Box::new(gtk::Orientation::Vertical, 0);
        content.append(&bar);
        content.append(&stack);

        let view = adw::ToolbarView::new();
        view.add_top_bar(&header);
        view.set_content(Some(&content));
        let page = adw::NavigationPage::builder().title("Stations").tag("stations").child(&view).build();

        let widgets = Rc::new(Widgets {
            refresh: refresh.clone(),
            bar,
            progress,
            stack,
            search: search.clone(),
            list,
            current: RefCell::new(None),
        });

        for button in [&refresh, &search] {
            let r = Rc::downgrade(radio);
            button.connect_clicked(move |_| {
                if let Some(radio) = r.upgrade() {
                    radio.scan();
                }
            });
        }
        let r = Rc::downgrade(radio);
        stop.connect_clicked(move |_| {
            if let Some(radio) = r.upgrade() {
                radio.stop_scan();
            }
        });

        // opened: at the station playing, or scanning if there is nothing
        let r = Rc::downgrade(radio);
        let w = Rc::downgrade(&widgets);
        page.connect_shown(move |_| {
            let (Some(radio), Some(widgets)) = (r.upgrade(), w.upgrade()) else { return };
            let state = radio.state();
            if radio.wants_scan() && state.headphones && !state.busy {
                radio.scan();
            }
            if let Some(row) = widgets.current.borrow().clone() {
                glib::idle_add_local_once(move || {
                    row.grab_focus();
                });
            }
        });

        // back from the list stops its scan, as in Android's
        let r = Rc::downgrade(radio);
        page.connect_hidden(move |_| {
            if let Some(radio) = r.upgrade()
                && radio.state().scan.is_some()
            {
                radio.stop_scan();
            }
        });

        widgets.render(&radio.state());
        widgets.render_stations(radio, &radio.stations(), radio.state().khz);
        let w = Rc::downgrade(&widgets);
        let r = Rc::downgrade(radio);
        let last_khz = RefCell::new(radio.state().khz);
        radio.connect(move |change| {
            let (Some(widgets), Some(radio)) = (w.upgrade(), r.upgrade()) else { return };
            let state = radio.state();
            match change {
                Change::State => {
                    widgets.render(&state);
                    if *last_khz.borrow() != state.khz {
                        *last_khz.borrow_mut() = state.khz;
                        widgets.render_stations(&radio, &radio.stations(), state.khz);
                    }
                }
                Change::Stations => widgets.render_stations(&radio, &radio.stations(), state.khz),
                _ => {}
            }
        });
        page.connect_destroy(move |_| {
            let _keep = &widgets;
        });

        StationsPage { page }
    }
}

impl Widgets {
    fn render(&self, s: &State) {
        let can_scan = s.headphones && !s.busy && s.scan.is_none();
        self.refresh.set_sensitive(can_scan);
        self.search.set_sensitive(can_scan);
        self.bar.set_reveal_child(s.scan.is_some());
        if let Some(scan) = s.scan {
            self.progress.set_label(&format!("Searching… {} MHz · {} found", format_mhz(scan.khz), scan.found));
        }
    }

    fn render_stations(&self, radio: &Rc<Radio>, stations: &[Station], current: u32) {
        self.list.remove_all();
        *self.current.borrow_mut() = None;
        for station in stations {
            let row = row(radio, station);
            if station.khz == current {
                row.add_css_class("current");
                *self.current.borrow_mut() = Some(row.clone());
            }
            self.list.append(&row);
        }
        self.stack.set_visible_child_name(if stations.is_empty() { "empty" } else { "list" });
    }
}

/// A station: its frequency and name, its radio text, and its star
fn row(radio: &Rc<Radio>, station: &Station) -> adw::ActionRow {
    let frequency = format!("{} MHz", format_mhz(station.khz));
    let (title, subtitle) = match (station.title().is_empty(), station.rt.is_empty()) {
        (true, true) => (frequency, String::new()),
        (true, false) => (frequency, station.rt.clone()),
        (false, true) => (station.title().to_string(), frequency),
        (false, false) => (station.title().to_string(), format!("{frequency} · {}", station.rt)),
    };
    let row = adw::ActionRow::builder()
        .title(title.as_str())
        .subtitle(subtitle.as_str())
        .use_markup(false)
        .subtitle_lines(2)
        .activatable(true)
        .build();

    // a station is a favorite on all its frequencies
    let favorite = radio.is_favorite(station.khz);
    let star = gtk::Button::builder()
        .icon_name(if favorite { "starred-symbolic" } else { "non-starred-symbolic" })
        .tooltip_text(if favorite { "Remove From Favorites" } else { "Add to Favorites" })
        .css_classes(["flat", "circular"])
        .valign(gtk::Align::Center)
        .build();
    row.add_suffix(&star);

    let khz = station.khz;
    let r = Rc::downgrade(radio);
    star.connect_clicked(move |_| {
        if let Some(radio) = r.upgrade() {
            radio.set_favorite(khz, !favorite);
        }
    });
    let r = Rc::downgrade(radio);
    row.connect_activated(move |_| {
        if let Some(radio) = r.upgrade() {
            radio.tune(khz);
        }
    });
    row
}
