//! The stations the radio knows, and the user's settings, in SQLite, as
//! the Android app keeps them: a row a frequency, with what RDS said of it
//! and what the user made of it.
//!
//! A favorite is a station, not a frequency: one that sends its identity
//! (PI) is a favorite on any of its frequencies, and taking the star off
//! takes it off all of them.

use std::path::Path;

use rusqlite::{Connection, OptionalExtension, params};

use crate::rds::RdsInfo;

pub use rusqlite::Error;
pub type Result<T> = rusqlite::Result<T>;

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Station {
    pub khz: u32,
    pub favorite: bool,
    /// What the user called it
    pub name: String,
    /// What it calls itself
    pub ps: String,
    pub rt: String,
    pub pi: Option<u16>,
    /// A favorite, on this frequency or another of the station's
    pub starred: bool,
}

impl Station {
    /// The name to show: the user's, else the station's
    pub fn title(&self) -> &str {
        if self.name.is_empty() { &self.ps } else { &self.name }
    }
}

/// The rows of the station a frequency is: the frequency's own, and those
/// with its PI
const SAME_STATION: &str =
    "(frequency = ?1 OR (pi <> 0 AND pi = (SELECT pi FROM stations WHERE frequency = ?1)))";

/// A station's row, as `s`, with whether it is a favorite on any of its
/// frequencies
const COLUMNS: &str = "s.frequency, s.favorite, s.name, s.ps, s.rt, s.pi,
     EXISTS (SELECT 1 FROM stations f WHERE f.favorite
             AND (f.frequency = s.frequency OR (s.pi <> 0 AND f.pi = s.pi)))";

pub struct StationStore {
    db: Connection,
}

impl StationStore {
    pub fn open(path: &Path) -> Result<Self> {
        Self::with(Connection::open(path)?)
    }

    pub fn open_in_memory() -> Result<Self> {
        Self::with(Connection::open_in_memory()?)
    }

    fn with(db: Connection) -> Result<Self> {
        db.execute_batch(
            "CREATE TABLE IF NOT EXISTS stations (
                 frequency INTEGER PRIMARY KEY,
                 favorite INTEGER NOT NULL DEFAULT 0,
                 name TEXT NOT NULL DEFAULT '',
                 ps TEXT NOT NULL DEFAULT '',
                 rt TEXT NOT NULL DEFAULT '',
                 pi INTEGER NOT NULL DEFAULT 0);
             CREATE TABLE IF NOT EXISTS settings (
                 key TEXT PRIMARY KEY,
                 value TEXT NOT NULL);",
        )?;
        Ok(StationStore { db })
    }

    fn row(r: &rusqlite::Row) -> Result<Station> {
        let pi: u32 = r.get(5)?;
        Ok(Station {
            khz: r.get(0)?,
            favorite: r.get(1)?,
            name: r.get(2)?,
            ps: r.get(3)?,
            rt: r.get(4)?,
            pi: (pi != 0).then_some(pi as u16),
            starred: r.get(6)?,
        })
    }

    fn query(&self, filter: &str) -> Result<Vec<Station>> {
        let sql = format!("SELECT {COLUMNS} FROM stations s {filter} ORDER BY s.frequency");
        let mut st = self.db.prepare(&sql)?;
        st.query_map([], Self::row)?.collect()
    }

    /// Every station known, by frequency
    pub fn stations(&self) -> Result<Vec<Station>> {
        self.query("")
    }

    pub fn favorites(&self) -> Result<Vec<Station>> {
        self.query("WHERE s.favorite")
    }

    pub fn station(&self, khz: u32) -> Result<Option<Station>> {
        self.db
            .query_row(&format!("SELECT {COLUMNS} FROM stations s WHERE s.frequency = ?1"), [khz], Self::row)
            .optional()
    }

    /// The station on this frequency is a favorite, on it or another of
    /// its frequencies
    pub fn is_favorite(&self, khz: u32) -> Result<bool> {
        self.db.query_row(
            &format!("SELECT EXISTS (SELECT 1 FROM stations WHERE favorite AND {SAME_STATION})"),
            [khz],
            |r| r.get(0),
        )
    }

    fn ensure(&self, khz: u32) -> Result<()> {
        self.db.execute("INSERT OR IGNORE INTO stations (frequency) VALUES (?1)", [khz])?;
        Ok(())
    }

    /// The star on, for the frequency; off, for the station: on all its
    /// frequencies, with the name the user gave it
    pub fn set_favorite(&self, khz: u32, favorite: bool) -> Result<()> {
        if favorite {
            self.ensure(khz)?;
            self.db.execute("UPDATE stations SET favorite = 1 WHERE frequency = ?1", [khz])?;
            // one star a station: off its other frequencies
            self.db.execute(
                "UPDATE stations SET favorite = 0
                 WHERE frequency <> ?1 AND pi <> 0 AND pi = (SELECT pi FROM stations WHERE frequency = ?1)",
                [khz],
            )?;
        } else {
            self.db.execute(
                &format!("UPDATE stations SET favorite = 0, name = '' WHERE {SAME_STATION}"),
                [khz],
            )?;
        }
        Ok(())
    }

    /// The user's name for it; an empty one gives it back its own
    pub fn rename(&self, khz: u32, name: &str) -> Result<()> {
        self.ensure(khz)?;
        self.db.execute("UPDATE stations SET name = ?2 WHERE frequency = ?1", params![khz, name.trim()])?;
        Ok(())
    }

    /// What RDS said of the station on the frequency; what it has not said
    /// (yet) stays as it was
    pub fn update_rds(&self, khz: u32, rds: &RdsInfo) -> Result<()> {
        self.ensure(khz)?;
        if !rds.ps.is_empty() {
            self.db.execute("UPDATE stations SET ps = ?2 WHERE frequency = ?1", params![khz, rds.ps])?;
        }
        if !rds.rt.is_empty() {
            self.db.execute("UPDATE stations SET rt = ?2 WHERE frequency = ?1", params![khz, rds.rt])?;
        }
        if let Some(pi) = rds.pi {
            self.db.execute("UPDATE stations SET pi = ?2 WHERE frequency = ?1", params![khz, pi])?;
            // starred before it said who it is, and starred already on
            // another of its frequencies: one star a station, the first
            self.db.execute(
                "UPDATE stations SET favorite = 0
                 WHERE frequency = ?1 AND favorite
                   AND EXISTS (SELECT 1 FROM stations WHERE frequency <> ?1 AND favorite AND pi = ?2)",
                params![khz, pi],
            )?;
        }
        Ok(())
    }

    /// The tuner went over to the station's alternative frequency: the new
    /// one is the same station, before its own RDS says so, with its name.
    /// What was known there of another station is not this one's: its
    /// name, text and star go; the station's own star stays, by its PI.
    pub fn moved(&self, from: u32, to: u32) -> Result<()> {
        self.ensure(to)?;
        self.db.execute(
            "UPDATE stations SET
                 name = CASE WHEN stations.pi = s.pi THEN stations.name ELSE s.name END,
                 rt = CASE WHEN stations.pi = s.pi THEN stations.rt ELSE '' END,
                 favorite = CASE WHEN stations.pi = s.pi THEN stations.favorite ELSE 0 END,
                 pi = s.pi,
                 ps = s.ps
             FROM (SELECT pi, ps, name FROM stations WHERE frequency = ?1 AND pi <> 0) AS s
             WHERE stations.frequency = ?2",
            [from, to],
        )?;
        Ok(())
    }

    /// Before a scan: what an earlier one found goes; the favorites, and
    /// the stations the user named, stay
    pub fn clear_found(&self) -> Result<()> {
        self.db.execute("DELETE FROM stations WHERE NOT favorite AND name = ''", [])?;
        Ok(())
    }

    pub fn add_found(&self, khz: u32) -> Result<()> {
        self.ensure(khz)
    }

    /// What f writes, in one transaction: one sync to the disk for all of it
    pub fn batch<T>(&self, f: impl FnOnce(&Self) -> T) -> Result<T> {
        let tx = self.db.unchecked_transaction()?;
        let out = f(self);
        tx.commit()?;
        Ok(out)
    }

    pub fn setting(&self, key: &str) -> Result<Option<String>> {
        self.db
            .query_row("SELECT value FROM settings WHERE key = ?1", [key], |r| r.get(0))
            .optional()
    }

    pub fn set_setting(&self, key: &str, value: &str) -> Result<()> {
        self.db.execute(
            "INSERT INTO settings (key, value) VALUES (?1, ?2)
             ON CONFLICT (key) DO UPDATE SET value = excluded.value",
            [key, value],
        )?;
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn rds(pi: Option<u16>, ps: &str, rt: &str) -> RdsInfo {
        RdsInfo { pi, ps: ps.into(), rt: rt.into(), ..Default::default() }
    }

    #[test]
    fn favorite_is_the_station_on_any_frequency() {
        let s = StationStore::open_in_memory().unwrap();
        s.update_rds(102_000, &rds(Some(0x7201), "RADIO 1", "")).unwrap();
        s.update_rds(98_300, &rds(Some(0x7201), "RADIO 1", "")).unwrap();
        s.update_rds(104_000, &rds(Some(0x7202), "OTHER", "")).unwrap();
        s.set_favorite(102_000, true).unwrap();
        assert!(s.is_favorite(102_000).unwrap());
        assert!(s.is_favorite(98_300).unwrap());
        assert!(!s.is_favorite(104_000).unwrap());
        assert_eq!(s.favorites().unwrap().len(), 1);

        // off on any frequency: off on all of them, the user's name gone
        s.rename(102_000, "Mine").unwrap();
        s.set_favorite(98_300, false).unwrap();
        assert!(!s.is_favorite(102_000).unwrap());
        assert_eq!(s.station(102_000).unwrap().unwrap().name, "");
    }

    #[test]
    fn every_station_says_whether_it_is_starred() {
        let s = StationStore::open_in_memory().unwrap();
        s.update_rds(102_000, &rds(Some(0x7201), "RADIO 1", "")).unwrap();
        s.update_rds(98_300, &rds(Some(0x7201), "RADIO 1", "")).unwrap();
        s.add_found(90_000).unwrap();
        s.set_favorite(102_000, true).unwrap();
        // the star as is_favorite has it, from the one query
        for st in s.stations().unwrap() {
            assert_eq!(st.starred, s.is_favorite(st.khz).unwrap(), "{st:?}");
        }
        let starred: Vec<u32> = s.stations().unwrap().iter().filter(|st| st.starred).map(|st| st.khz).collect();
        assert_eq!(starred, [98_300, 102_000]);
        assert!(s.station(98_300).unwrap().unwrap().starred);
    }

    #[test]
    fn without_pi_a_favorite_is_its_frequency() {
        let s = StationStore::open_in_memory().unwrap();
        s.add_found(90_000).unwrap();
        s.add_found(91_000).unwrap();
        s.set_favorite(90_000, true).unwrap();
        assert!(s.is_favorite(90_000).unwrap());
        assert!(!s.is_favorite(91_000).unwrap());
        assert!(!s.is_favorite(95_000).unwrap());
    }

    #[test]
    fn titles() {
        let s = StationStore::open_in_memory().unwrap();
        s.update_rds(102_000, &rds(None, "RADIO 1", "News")).unwrap();
        assert_eq!(s.station(102_000).unwrap().unwrap().title(), "RADIO 1");
        s.rename(102_000, "  Mine ").unwrap();
        let st = s.station(102_000).unwrap().unwrap();
        assert_eq!(st.title(), "Mine");
        assert_eq!(st.rt, "News");
        s.rename(102_000, "").unwrap();
        assert_eq!(s.station(102_000).unwrap().unwrap().title(), "RADIO 1");
    }

    #[test]
    fn rds_keeps_what_was_not_said_again() {
        let s = StationStore::open_in_memory().unwrap();
        s.update_rds(102_000, &rds(Some(1), "RADIO 1", "News")).unwrap();
        s.update_rds(102_000, &rds(None, "", "")).unwrap();
        let st = s.station(102_000).unwrap().unwrap();
        assert_eq!((st.pi, st.ps.as_str(), st.rt.as_str()), (Some(1), "RADIO 1", "News"));
    }

    #[test]
    fn moving_takes_the_station_along() {
        let s = StationStore::open_in_memory().unwrap();
        s.update_rds(102_000, &rds(Some(0x7201), "RADIO 1", "")).unwrap();
        s.set_favorite(102_000, true).unwrap();
        s.moved(102_000, 98_300).unwrap();
        let st = s.station(98_300).unwrap().unwrap();
        assert_eq!((st.pi, st.ps.as_str()), (Some(0x7201), "RADIO 1"));
        assert!(s.is_favorite(98_300).unwrap());
        // from a frequency with no identity: nothing to take
        s.moved(90_000, 91_000).unwrap();
        assert_eq!(s.station(91_000).unwrap().unwrap().pi, None);
    }

    #[test]
    fn moving_over_another_station_takes_its_place() {
        let s = StationStore::open_in_memory().unwrap();
        // another station once known on 98.3, named and starred
        s.update_rds(98_300, &rds(Some(0x5555), "TALK", "Talk show")).unwrap();
        s.rename(98_300, "Talk").unwrap();
        s.set_favorite(98_300, true).unwrap();
        s.update_rds(102_000, &rds(Some(0x7201), "RADIO 1", "")).unwrap();
        s.rename(102_000, "My FM").unwrap();
        s.set_favorite(102_000, true).unwrap();

        s.moved(102_000, 98_300).unwrap();
        let st = s.station(98_300).unwrap().unwrap();
        assert_eq!((st.pi, st.title(), st.rt.as_str(), st.favorite), (Some(0x7201), "My FM", "", false));
        // the station's own star, by its PI
        assert!(st.starred);
        assert_eq!(s.favorites().unwrap().iter().map(|f| f.khz).collect::<Vec<_>>(), [102_000]);
    }

    #[test]
    fn moving_onto_its_own_frequency_keeps_what_is_there() {
        let s = StationStore::open_in_memory().unwrap();
        s.update_rds(102_000, &rds(Some(0x7201), "RADIO 1", "")).unwrap();
        s.update_rds(98_300, &rds(Some(0x7201), "RADIO 1", "News")).unwrap();
        s.rename(98_300, "Mine").unwrap();
        s.set_favorite(98_300, true).unwrap();
        s.moved(102_000, 98_300).unwrap();
        let st = s.station(98_300).unwrap().unwrap();
        assert_eq!((st.title(), st.rt.as_str(), st.favorite), ("Mine", "News", true));
    }

    #[test]
    fn a_station_has_one_star() {
        let s = StationStore::open_in_memory().unwrap();
        s.update_rds(102_000, &rds(Some(0x7201), "RADIO 1", "")).unwrap();
        s.set_favorite(102_000, true).unwrap();
        // starred on a frequency before its RDS said it is the same station
        s.add_found(98_300).unwrap();
        s.set_favorite(98_300, true).unwrap();
        s.update_rds(98_300, &rds(Some(0x7201), "RADIO 1", "")).unwrap();
        assert_eq!(s.favorites().unwrap().iter().map(|f| f.khz).collect::<Vec<_>>(), [102_000]);
        assert!(s.is_favorite(98_300).unwrap());

        // starred where it is known to be the station: the star moves there
        s.update_rds(104_000, &rds(Some(0x7201), "RADIO 1", "")).unwrap();
        s.set_favorite(104_000, true).unwrap();
        assert_eq!(s.favorites().unwrap().iter().map(|f| f.khz).collect::<Vec<_>>(), [104_000]);
    }

    #[test]
    fn a_scan_keeps_the_names_given() {
        let s = StationStore::open_in_memory().unwrap();
        s.add_found(90_000).unwrap();
        s.add_found(95_000).unwrap();
        s.rename(95_000, "Mine").unwrap();
        s.clear_found().unwrap();
        let left: Vec<u32> = s.stations().unwrap().iter().map(|st| st.khz).collect();
        assert_eq!(left, [95_000]);
    }

    #[test]
    fn a_scan_keeps_the_favorites() {
        let s = StationStore::open_in_memory().unwrap();
        for f in [90_000, 95_000, 100_000] {
            s.add_found(f).unwrap();
        }
        s.set_favorite(95_000, true).unwrap();
        s.clear_found().unwrap();
        let left: Vec<u32> = s.stations().unwrap().iter().map(|st| st.khz).collect();
        assert_eq!(left, vec![95_000]);
    }

    #[test]
    fn stations_by_frequency() {
        let s = StationStore::open_in_memory().unwrap();
        for f in [100_000, 90_000, 95_000] {
            s.add_found(f).unwrap();
        }
        let all: Vec<u32> = s.stations().unwrap().iter().map(|st| st.khz).collect();
        assert_eq!(all, vec![90_000, 95_000, 100_000]);
    }

    #[test]
    fn settings() {
        let s = StationStore::open_in_memory().unwrap();
        assert_eq!(s.setting("region").unwrap(), None);
        s.set_setting("region", "world").unwrap();
        s.set_setting("region", "japan").unwrap();
        assert_eq!(s.setting("region").unwrap().as_deref(), Some("japan"));
    }

    #[test]
    fn kept_in_a_file() {
        let dir = std::env::temp_dir().join(format!("fm-core-test-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("stations.db");
        {
            let s = StationStore::open(&path).unwrap();
            s.set_favorite(102_000, true).unwrap();
        }
        let s = StationStore::open(&path).unwrap();
        assert!(s.is_favorite(102_000).unwrap());
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
