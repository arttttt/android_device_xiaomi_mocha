//! The stations found, on the radio's page: the band's stations in a grid,
//! each a tap away, the one playing marked, and a search of the band from
//! there. The grid changes where the stations do: a station found is a
//! card put in.

use std::cell::RefCell;
use std::rc::Rc;

use adw::prelude::*;
use fm_core::format_mhz;
use fm_core::stations::Station;

use super::diff::{self, Edit};
use crate::radio::{Radio, State};

pub struct StationGrid {
    pub widget: gtk::Box,
    flow: gtk::FlowBox,
    empty: gtk::Label,
    search: gtk::Button,
    /// The cards, by frequency, as shown
    cards: RefCell<Vec<Card>>,
}

/// What a card shows of a station
#[derive(Clone, Debug, PartialEq, Eq)]
struct CardView {
    khz: u32,
    title: String,
    current: bool,
}

struct Card {
    view: CardView,
    child: gtk::FlowBoxChild,
    title: gtk::Label,
}

impl StationGrid {
    pub fn new(radio: &Rc<Radio>) -> Rc<Self> {
        let heading = gtk::Label::builder()
            .label("Stations")
            .css_classes(["heading"])
            .xalign(0.0)
            .hexpand(true)
            .build();
        let search = gtk::Button::builder()
            .icon_name("view-refresh-symbolic")
            .tooltip_text("Search for Stations")
            .css_classes(["flat", "circular"])
            .build();
        let top = gtk::Box::new(gtk::Orientation::Horizontal, 6);
        top.append(&heading);
        top.append(&search);

        let flow = gtk::FlowBox::builder()
            .selection_mode(gtk::SelectionMode::None)
            .activate_on_single_click(true)
            .homogeneous(true)
            .min_children_per_line(3)
            .max_children_per_line(6)
            .column_spacing(6)
            .row_spacing(6)
            .build();
        let empty = gtk::Label::builder()
            .label("Search the band for the stations heard here")
            .css_classes(["dim-label"])
            .xalign(0.0)
            .wrap(true)
            .build();

        let widget = gtk::Box::builder().orientation(gtk::Orientation::Vertical).spacing(12).build();
        widget.append(&top);
        widget.append(&flow);
        widget.append(&empty);

        let grid = Rc::new(StationGrid { widget, flow: flow.clone(), empty, search: search.clone(), cards: RefCell::new(Vec::new()) });

        let r = Rc::downgrade(radio);
        search.connect_clicked(move |_| {
            if let Some(radio) = r.upgrade() {
                radio.scan();
            }
        });
        let r = Rc::downgrade(radio);
        let g = Rc::downgrade(&grid);
        flow.connect_child_activated(move |_, child| {
            let (Some(radio), Some(grid)) = (r.upgrade(), g.upgrade()) else { return };
            let khz = grid.cards.borrow().get(child.index() as usize).map(|c| c.view.khz);
            if let Some(khz) = khz {
                radio.tune(khz);
            }
        });
        grid
    }

    pub fn render_state(&self, s: &State) {
        self.search.set_sensitive(s.headphones && !s.busy && s.scan.is_none());
    }

    pub fn render(&self, stations: &[Station], current: u32) {
        let views: Vec<CardView> = stations
            .iter()
            .map(|s| CardView { khz: s.khz, title: s.title().to_string(), current: s.khz == current })
            .collect();
        let mut cards = self.cards.borrow_mut();
        let shown: Vec<CardView> = cards.iter().map(|c| c.view.clone()).collect();
        for edit in diff::edits(&shown, &views, |v| v.khz) {
            match edit {
                Edit::Insert { at, from } => {
                    let card = Card::new(views[from].clone());
                    self.flow.insert(&card.child, at as i32);
                    cards.insert(at, card);
                }
                Edit::Update { at, from } => cards[at].show(views[from].clone()),
                Edit::Remove { at } => self.flow.remove(&cards.remove(at).child),
            }
        }
        self.empty.set_visible(views.is_empty());
    }
}

impl Card {
    /// A station: its frequency, and its name below if it has one, both in
    /// the middle of the card, as tall as the grid's tallest
    fn new(view: CardView) -> Self {
        let frequency = gtk::Label::builder()
            .label(format_mhz(view.khz))
            .css_classes(["title-4", "station-frequency"])
            .build();
        let title = gtk::Label::builder()
            .css_classes(["caption", "dim-label"])
            .ellipsize(gtk::pango::EllipsizeMode::End)
            .max_width_chars(10)
            .build();
        let lines = gtk::Box::builder()
            .orientation(gtk::Orientation::Vertical)
            .spacing(2)
            .valign(gtk::Align::Center)
            .vexpand(true)
            .hexpand(true)
            .build();
        lines.append(&frequency);
        lines.append(&title);
        let content = gtk::Box::builder().css_classes(["card", "station"]).build();
        content.append(&lines);
        let child = gtk::FlowBoxChild::builder().child(&content).build();
        let mut card = Card { view: view.clone(), child, title };
        card.show(view);
        card
    }

    fn show(&mut self, view: CardView) {
        self.title.set_label(&view.title);
        self.title.set_visible(!view.title.is_empty());
        if let Some(content) = self.child.child() {
            if view.current {
                content.add_css_class("current");
            } else {
                content.remove_css_class("current");
            }
        }
        self.view = view;
    }
}
