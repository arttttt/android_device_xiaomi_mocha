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

use super::diff::{self, Edit};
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
    /// The list's rows, by frequency, as shown
    rows: RefCell<Vec<Row>>,
}

/// What a row shows of a station
#[derive(Clone, Debug, PartialEq, Eq)]
struct RowView {
    khz: u32,
    title: String,
    subtitle: String,
    starred: bool,
    /// The station playing
    current: bool,
}

struct Row {
    view: RowView,
    row: adw::ActionRow,
    star: gtk::Button,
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
            rows: RefCell::new(Vec::new()),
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
            let current = widgets.rows.borrow().iter().find(|r| r.view.current).map(|r| r.row.clone());
            if let Some(row) = current {
                glib::idle_add_local_once(move || {
                    row.grab_focus();
                });
            }
        });

        // back from the list stops its scan, as in Android's
        let r = Rc::downgrade(radio);
        page.connect_hidden(move |_| {
            // the one asked for with the radio coming on too
            if let Some(radio) = r.upgrade() {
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

    /// The list changed where the stations did: a station found is a row
    /// put in, not the list made anew
    fn render_stations(&self, radio: &Rc<Radio>, stations: &[Station], current: u32) {
        let views: Vec<RowView> = stations.iter().map(|s| RowView::of(s, current)).collect();
        let mut rows = self.rows.borrow_mut();
        let shown: Vec<RowView> = rows.iter().map(|r| r.view.clone()).collect();
        for edit in diff::edits(&shown, &views, |v| v.khz) {
            match edit {
                Edit::Insert { at, from } => {
                    let row = Row::new(radio, views[from].clone());
                    self.list.insert(&row.row, at as i32);
                    rows.insert(at, row);
                }
                Edit::Update { at, from } => rows[at].show(views[from].clone()),
                Edit::Remove { at } => self.list.remove(&rows.remove(at).row),
            }
        }
        self.stack.set_visible_child_name(if views.is_empty() { "empty" } else { "list" });
    }
}

impl RowView {
    fn of(station: &Station, current: u32) -> Self {
        let frequency = format!("{} MHz", format_mhz(station.khz));
        let (title, subtitle) = match (station.title().is_empty(), station.rt.is_empty()) {
            (true, true) => (frequency, String::new()),
            (true, false) => (frequency, station.rt.clone()),
            (false, true) => (station.title().to_string(), frequency),
            (false, false) => (station.title().to_string(), format!("{frequency} · {}", station.rt)),
        };
        RowView { khz: station.khz, title, subtitle, starred: station.starred, current: station.khz == current }
    }
}

impl Row {
    /// A station: its frequency and name, its radio text, and its star
    fn new(radio: &Rc<Radio>, view: RowView) -> Self {
        let row = adw::ActionRow::builder()
            .use_markup(false)
            .subtitle_lines(2)
            .activatable(true)
            .build();
        let star = gtk::Button::builder()
            .css_classes(["flat", "circular"])
            .valign(gtk::Align::Center)
            .build();
        row.add_suffix(&star);

        // a station is a favorite on all its frequencies
        let khz = view.khz;
        let r = Rc::downgrade(radio);
        star.connect_clicked(move |_| {
            if let Some(radio) = r.upgrade() {
                radio.set_favorite(khz, !radio.is_favorite(khz));
            }
        });
        let r = Rc::downgrade(radio);
        row.connect_activated(move |_| {
            if let Some(radio) = r.upgrade() {
                radio.tune(khz);
            }
        });

        let mut this = Row { view: view.clone(), row, star };
        this.show(view);
        this
    }

    fn show(&mut self, view: RowView) {
        let r = &self.row;
        r.set_title(&view.title);
        r.set_subtitle(&view.subtitle);
        if view.current {
            r.add_css_class("current");
        } else {
            r.remove_css_class("current");
        }
        self.star.set_icon_name(if view.starred { "starred-symbolic" } else { "non-starred-symbolic" });
        self.star
            .set_tooltip_text(Some(if view.starred { "Remove From Favorites" } else { "Add to Favorites" }));
        self.view = view;
    }
}
