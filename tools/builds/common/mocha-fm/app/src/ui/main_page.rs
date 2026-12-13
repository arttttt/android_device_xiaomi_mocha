//! The radio's page, laid out as the Android app's main screen: "FM", the
//! frequency big, the station's name and radio text, five buttons (seek
//! down, a step down, the star, a step up, seek up), play and stop, and the
//! favorites below, and the stations found below them, a tap away each.
//! Without headphones, the radio has no antenna: the page
//! asks for them instead.

use std::cell::RefCell;
use std::rc::Rc;

use adw::prelude::*;
use fm_core::format_mhz;
use fm_core::stations::Station;
use gtk::gio;

use super::station_grid::StationGrid;
use crate::radio::{Change, Power, Radio, State};

pub struct MainPage {
    pub page: adw::NavigationPage,
}

struct Widgets {
    stack: gtk::Stack,
    frequency: gtk::Label,
    title: gtk::Label,
    text: gtk::Label,
    status: gtk::Label,
    controls: [gtk::Button; 4],
    favorite: gtk::Button,
    play: gtk::Button,
    speaker: gtk::ToggleButton,
    favorites: gtk::FlowBox,
    no_favorites: gtk::Label,
    /// The favorites as the grid shows them, in its order
    shown: RefCell<Vec<CardView>>,
    stations: Rc<StationGrid>,
}

/// What a favorite's card shows
#[derive(Clone, Debug, PartialEq, Eq)]
struct CardView {
    khz: u32,
    title: String,
    current: bool,
}

fn control(icon: &str, tooltip: &str) -> gtk::Button {
    gtk::Button::builder()
        .icon_name(icon)
        .tooltip_text(tooltip)
        .css_classes(["circular", "control"])
        .valign(gtk::Align::Center)
        .build()
}

fn label(classes: &[&str]) -> gtk::Label {
    gtk::Label::builder()
        .css_classes(classes.iter().map(|c| c.to_string()).collect::<Vec<_>>())
        .wrap(true)
        .wrap_mode(gtk::pango::WrapMode::WordChar)
        .justify(gtk::Justification::Center)
        .build()
}

impl MainPage {
    pub fn new(radio: &Rc<Radio>, nav: &adw::NavigationView, stations: &adw::NavigationPage, menu: &gio::Menu) -> Self {
        let header = adw::HeaderBar::new();
        let menu_button = gtk::MenuButton::builder()
            .icon_name("open-menu-symbolic")
            .tooltip_text("Main Menu")
            .menu_model(menu)
            .primary(true)
            .build();
        header.pack_end(&menu_button);
        let list_button = gtk::Button::builder()
            .icon_name("view-list-bullet-symbolic")
            .tooltip_text("Stations")
            .build();
        header.pack_end(&list_button);
        let speaker = gtk::ToggleButton::builder()
            .icon_name("audio-speakers-symbolic")
            .tooltip_text("Play on the Speaker")
            .build();
        header.pack_start(&speaker);

        // the radio
        let fm = gtk::Label::builder().label("FM").css_classes(["caption-heading", "dim-label"]).build();
        let frequency = gtk::Label::builder().css_classes(["frequency"]).build();
        let unit = gtk::Label::builder().label("MHz").css_classes(["frequency-unit", "dim-label"]).build();
        let dial = gtk::Box::builder().spacing(8).halign(gtk::Align::Center).build();
        dial.set_baseline_position(gtk::BaselinePosition::Bottom);
        frequency.set_valign(gtk::Align::Baseline);
        unit.set_valign(gtk::Align::Baseline);
        dial.append(&frequency);
        dial.append(&unit);
        let title = label(&["title-1"]);
        let text = label(&["dim-label"]);
        text.set_lines(3);
        text.set_ellipsize(gtk::pango::EllipsizeMode::End);
        let status = label(&["caption", "dim-label"]);

        let info = gtk::Box::builder().orientation(gtk::Orientation::Vertical).spacing(6).build();
        for w in [fm.upcast_ref::<gtk::Widget>(), dial.upcast_ref(), title.upcast_ref(), text.upcast_ref(), status.upcast_ref()] {
            info.append(w);
        }

        let seek_down = control("media-skip-backward-symbolic", "Previous Station");
        let step_down = control("list-remove-symbolic", "Down a Step");
        let favorite = control("non-starred-symbolic", "Favorite");
        let step_up = control("list-add-symbolic", "Up a Step");
        let seek_up = control("media-skip-forward-symbolic", "Next Station");
        let row = gtk::Box::builder().spacing(12).halign(gtk::Align::Center).build();
        for b in [&seek_down, &step_down, &favorite, &step_up, &seek_up] {
            row.append(b);
        }

        let play = gtk::Button::builder()
            .icon_name("media-playback-start-symbolic")
            .tooltip_text("Play")
            .css_classes(["circular", "suggested-action", "play"])
            .halign(gtk::Align::Center)
            .build();

        // the favorites
        let heading = gtk::Label::builder()
            .label("Favorites")
            .css_classes(["heading"])
            .xalign(0.0)
            .build();
        let favorites = gtk::FlowBox::builder()
            .selection_mode(gtk::SelectionMode::None)
            .activate_on_single_click(true)
            .homogeneous(true)
            .min_children_per_line(3)
            .max_children_per_line(5)
            .column_spacing(8)
            .row_spacing(8)
            .build();
        let no_favorites = gtk::Label::builder()
            .label("Stations you star show here")
            .css_classes(["dim-label"])
            .xalign(0.0)
            .build();

        let content = gtk::Box::builder()
            .orientation(gtk::Orientation::Vertical)
            .spacing(24)
            .margin_top(18)
            .margin_bottom(24)
            .margin_start(12)
            .margin_end(12)
            .build();
        content.append(&info);
        content.append(&row);
        content.append(&play);
        let favorites_box = gtk::Box::builder().orientation(gtk::Orientation::Vertical).spacing(12).margin_top(12).build();
        favorites_box.append(&heading);
        favorites_box.append(&favorites);
        favorites_box.append(&no_favorites);
        content.append(&favorites_box);
        let grid = StationGrid::new(radio);
        grid.widget.set_margin_top(12);
        content.append(&grid.widget);

        let clamp = adw::Clamp::builder().maximum_size(640).child(&content).build();
        let scrolled = gtk::ScrolledWindow::builder()
            .hscrollbar_policy(gtk::PolicyType::Never)
            .child(&clamp)
            .build();

        let antenna = adw::StatusPage::builder()
            .icon_name("audio-headphones-symbolic")
            .title("Plug In Headphones")
            .description("The headphones are the radio's antenna")
            .build();

        let stack = gtk::Stack::builder().transition_type(gtk::StackTransitionType::Crossfade).build();
        stack.add_named(&scrolled, Some("radio"));
        stack.add_named(&antenna, Some("antenna"));

        let view = adw::ToolbarView::new();
        view.add_top_bar(&header);
        view.set_content(Some(&stack));
        let page = adw::NavigationPage::builder().title("FM Radio").tag("radio").child(&view).build();

        let widgets = Rc::new(Widgets {
            stack,
            frequency,
            title,
            text,
            status,
            controls: [seek_down.clone(), step_down.clone(), step_up.clone(), seek_up.clone()],
            favorite: favorite.clone(),
            play: play.clone(),
            speaker: speaker.clone(),
            favorites: favorites.clone(),
            no_favorites,
            shown: RefCell::new(Vec::new()),
            stations: grid,
        });

        // what the user does
        let r = Rc::downgrade(radio);
        let on = move |f: fn(&Radio)| {
            let r = r.clone();
            move |_: &gtk::Button| {
                if let Some(radio) = r.upgrade() {
                    f(&radio);
                }
            }
        };
        seek_down.connect_clicked(on(|r| r.seek(false)));
        step_down.connect_clicked(on(|r| r.step(false)));
        favorite.connect_clicked(on(|r| r.toggle_favorite()));
        step_up.connect_clicked(on(|r| r.step(true)));
        seek_up.connect_clicked(on(|r| r.seek(true)));
        play.connect_clicked(on(|r| r.toggle()));

        let r = Rc::downgrade(radio);
        speaker.connect_toggled(move |b| {
            if let Some(radio) = r.upgrade()
                && radio.state().speaker != b.is_active()
            {
                radio.set_speaker(b.is_active());
            }
        });

        let n = nav.downgrade();
        let s = stations.downgrade();
        list_button.connect_clicked(move |_| {
            if let (Some(nav), Some(stations)) = (n.upgrade(), s.upgrade()) {
                nav.push(&stations);
            }
        });

        let r = Rc::downgrade(radio);
        let w = Rc::downgrade(&widgets);
        favorites.connect_child_activated(move |_, child| {
            let (Some(radio), Some(widgets)) = (r.upgrade(), w.upgrade()) else { return };
            let khz = widgets.shown.borrow().get(child.index() as usize).map(|c| c.khz);
            if let Some(khz) = khz {
                radio.tune(khz);
            }
        });

        // what the radio does
        widgets.render(&radio.state());
        widgets.render_lists(radio, radio.state().khz);
        let w = Rc::downgrade(&widgets);
        let r = Rc::downgrade(radio);
        let last_khz = RefCell::new(radio.state().khz);
        radio.connect(move |change| {
            let (Some(widgets), Some(radio)) = (w.upgrade(), r.upgrade()) else { return };
            match change {
                Change::State => {
                    let state = radio.state();
                    widgets.render(&state);
                    // the station playing marked in the grids
                    if *last_khz.borrow() != state.khz {
                        *last_khz.borrow_mut() = state.khz;
                        widgets.render_lists(&radio, state.khz);
                    }
                }
                Change::Stations => widgets.render_lists(&radio, radio.state().khz),
                _ => {}
            }
        });
        // the handlers hold the widgets weakly: the page keeps them
        page.connect_destroy(move |_| {
            let _keep = &widgets;
        });

        MainPage { page }
    }
}

impl Widgets {
    fn render(&self, s: &State) {
        self.stack.set_visible_child_name(if s.headphones { "radio" } else { "antenna" });
        self.frequency.set_label(&format_mhz(s.khz));
        self.title.set_label(&s.title);
        self.title.set_visible(!s.title.is_empty());
        self.text.set_label(&s.text);
        self.text.set_visible(!s.text.is_empty());

        let status = match (s.power, s.scan) {
            (_, Some(scan)) => format!("Searching… {} MHz", format_mhz(scan.khz)),
            (Power::Off, None) => "Off".to_string(),
            (Power::Starting, None) => "Starting…".to_string(),
            (Power::On, None) if s.busy => "Tuning…".to_string(),
            (Power::On, None) => {
                format!("{} · Signal {}%", if s.stereo { "Stereo" } else { "Mono" }, s.signal)
            }
        };
        self.status.set_label(&status);

        // with the radio off, as in Android's: only play
        let can_tune = s.headphones && s.power == Power::On && !s.busy;
        for b in &self.controls {
            b.set_sensitive(can_tune);
        }
        self.favorite.set_sensitive(can_tune);
        self.favorite.set_icon_name(if s.favorite { "starred-symbolic" } else { "non-starred-symbolic" });
        self.favorite
            .set_tooltip_text(Some(if s.favorite { "Remove From Favorites" } else { "Add to Favorites" }));

        let off = s.power == Power::Off;
        self.play.set_icon_name(if off { "media-playback-start-symbolic" } else { "media-playback-stop-symbolic" });
        self.play.set_tooltip_text(Some(if off { "Play" } else { "Stop" }));
        self.play.set_sensitive(s.headphones && s.power != Power::Starting && s.scan.is_none());

        self.speaker.set_visible(s.headphones);
        if self.speaker.is_active() != s.speaker {
            self.speaker.set_active(s.speaker);
        }
        self.stations.render_state(s);
    }

    fn render_lists(&self, radio: &Radio, current: u32) {
        self.render_favorites(&radio.favorites(), current);
        self.stations.render(&radio.stations(), current);
    }

    /// The grid made anew only when what it shows changed: the favorites
    /// are few, and the stations change on every scan and every radio text
    fn render_favorites(&self, favorites: &[Station], current: u32) {
        let views: Vec<CardView> = favorites
            .iter()
            .map(|s| CardView { khz: s.khz, title: s.title().to_string(), current: s.khz == current })
            .collect();
        if *self.shown.borrow() == views {
            return;
        }
        while let Some(child) = self.favorites.first_child() {
            self.favorites.remove(&child);
        }
        for view in &views {
            self.favorites.append(&card(view));
        }
        self.no_favorites.set_visible(views.is_empty());
        *self.shown.borrow_mut() = views;
    }
}

/// A favorite in the grid: its frequency and name, and a menu to rename it
/// or take its star off
fn card(view: &CardView) -> gtk::Widget {
    let frequency = gtk::Label::builder()
        .label(format_mhz(view.khz))
        .css_classes(["title-3", "favorite-frequency"])
        .xalign(0.0)
        .hexpand(true)
        .build();
    let menu = gio::Menu::new();
    let rename = gio::MenuItem::new(Some("_Rename…"), None);
    rename.set_action_and_target_value(Some("win.rename"), Some(&view.khz.to_variant()));
    menu.append_item(&rename);
    let remove = gio::MenuItem::new(Some("Remove From _Favorites"), None);
    remove.set_action_and_target_value(Some("win.unfavorite"), Some(&view.khz.to_variant()));
    menu.append_item(&remove);
    let more = gtk::MenuButton::builder()
        .icon_name("view-more-symbolic")
        .tooltip_text("More")
        .menu_model(&menu)
        .css_classes(["flat", "circular"])
        .valign(gtk::Align::Start)
        .build();
    let top = gtk::Box::new(gtk::Orientation::Horizontal, 0);
    top.append(&frequency);
    top.append(&more);

    let name = gtk::Label::builder()
        .label(view.title.as_str())
        .css_classes(["caption"])
        .xalign(0.0)
        .wrap(true)
        .wrap_mode(gtk::pango::WrapMode::WordChar)
        .lines(2)
        .ellipsize(gtk::pango::EllipsizeMode::End)
        .build();

    let card = gtk::Box::builder()
        .orientation(gtk::Orientation::Vertical)
        .spacing(2)
        .css_classes(["card", "favorite"])
        .build();
    if view.current {
        card.add_css_class("current");
    }
    card.append(&top);
    card.append(&name);
    card.upcast()
}
