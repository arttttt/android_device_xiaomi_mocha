//! The stations kept on a thread of their own: a write to SQLite waits on
//! the disk, and the app's thread has the windows to draw. What is to be
//! kept goes to the keeper; it writes what has come in one transaction,
//! and answers with the stations as they are after it, for the app to
//! show from memory.

use std::sync::mpsc::{self, Receiver, Sender};
use std::thread::{self, JoinHandle};

use crate::rds::RdsInfo;
use crate::stations::{Station, StationStore};

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Write {
    Favorite { khz: u32, on: bool },
    Rename { khz: u32, name: String },
    Rds { khz: u32, rds: RdsInfo },
    /// The tuner went over to the station's alternative frequency
    Moved { from: u32, to: u32 },
    /// Before a scan
    ClearFound,
    Found(u32),
    Setting { key: &'static str, value: String },
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Kept {
    /// Every station, by frequency, after the writes
    Stations(Vec<Station>),
    Failed(String),
}

pub struct Keeper {
    tx: Option<Sender<Write>>,
    thread: Option<JoinHandle<()>>,
}

impl Keeper {
    pub fn spawn(store: StationStore, emit: impl Fn(Kept) + Send + 'static) -> Keeper {
        let (tx, rx) = mpsc::channel();
        let thread = thread::Builder::new()
            .name("stations".into())
            .spawn(move || run(&store, &rx, &emit))
            .expect("a thread for the stations");
        Keeper { tx: Some(tx), thread: Some(thread) }
    }

    pub fn send(&self, write: Write) {
        if let Some(tx) = &self.tx {
            let _ = tx.send(write);
        }
    }
}

/// What was sent is written before the keeper goes: it never waits on
/// anything but the disk
impl Drop for Keeper {
    fn drop(&mut self) {
        self.tx = None;
        if let Some(t) = self.thread.take() {
            let _ = t.join();
        }
    }
}

fn run(store: &StationStore, rx: &Receiver<Write>, emit: &dyn Fn(Kept)) {
    while let Ok(first) = rx.recv() {
        let writes: Vec<Write> = std::iter::once(first).chain(rx.try_iter()).collect();
        let changed = store.batch(|store| {
            let mut changed = false;
            for write in writes {
                match apply(store, write) {
                    Ok(c) => changed |= c,
                    Err(e) => emit(Kept::Failed(e.to_string())),
                }
            }
            changed
        });
        match changed.and_then(|changed| if changed { store.stations().map(Some) } else { Ok(None) }) {
            Ok(Some(stations)) => emit(Kept::Stations(stations)),
            Ok(None) => {}
            Err(e) => emit(Kept::Failed(e.to_string())),
        }
    }
}

/// The write done; whether it changed the stations
fn apply(store: &StationStore, write: Write) -> crate::stations::Result<bool> {
    match write {
        Write::Favorite { khz, on } => store.set_favorite(khz, on)?,
        Write::Rename { khz, name } => store.rename(khz, &name)?,
        Write::Rds { khz, rds } => store.update_rds(khz, &rds)?,
        Write::Moved { from, to } => store.moved(from, to)?,
        Write::ClearFound => store.clear_found()?,
        Write::Found(khz) => store.add_found(khz)?,
        Write::Setting { key, value } => {
            store.set_setting(key, &value)?;
            return Ok(false);
        }
    }
    Ok(true)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::Duration;

    fn keeper() -> (Keeper, Receiver<Kept>) {
        let (tx, rx) = mpsc::channel();
        let keeper = Keeper::spawn(StationStore::open_in_memory().unwrap(), move |k| {
            let _ = tx.send(k);
        });
        (keeper, rx)
    }

    fn khz(stations: &[Station]) -> Vec<u32> {
        stations.iter().map(|s| s.khz).collect()
    }

    #[test]
    fn writes_come_back_as_the_stations() {
        let (keeper, rx) = keeper();
        keeper.send(Write::Found(95_000));
        keeper.send(Write::Found(90_000));
        keeper.send(Write::Favorite { khz: 95_000, on: true });
        drop(keeper);
        // however the writes came in bursts, the last answer has them all
        let last = rx.iter().last().unwrap();
        let Kept::Stations(stations) = last else { panic!("{last:?}") };
        assert_eq!(khz(&stations), [90_000, 95_000]);
        assert!(stations[1].favorite && stations[1].starred);
        assert!(!stations[0].starred);
    }

    #[test]
    fn a_setting_alone_is_not_answered() {
        let (keeper, rx) = keeper();
        keeper.send(Write::Setting { key: "region", value: "japan".into() });
        assert!(rx.recv_timeout(Duration::from_millis(200)).is_err());
        keeper.send(Write::Found(90_000));
        let Ok(Kept::Stations(stations)) = rx.recv_timeout(Duration::from_secs(5)) else { panic!() };
        assert_eq!(khz(&stations), [90_000]);
    }

    #[test]
    fn what_was_sent_is_on_the_disk_once_the_keeper_goes() {
        let dir = std::env::temp_dir().join(format!("fm-core-keeper-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("stations.db");
        {
            let keeper = Keeper::spawn(StationStore::open(&path).unwrap(), |_| {});
            keeper.send(Write::Setting { key: "frequency", value: "102000".into() });
            keeper.send(Write::Favorite { khz: 102_000, on: true });
        }
        let store = StationStore::open(&path).unwrap();
        assert_eq!(store.setting("frequency").unwrap().as_deref(), Some("102000"));
        assert!(store.is_favorite(102_000).unwrap());
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
