//! The FM bands of the world's regions, as the Android app has them: the
//! limits, the step the stations keep to, and the transmitters'
//! de-emphasis. The user picks one; until then, the country's, by the time
//! zone (a tablet may have no SIM to tell) or by the language.

use std::path::Path;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Band {
    pub low_khz: u32,
    pub high_khz: u32,
    pub step_khz: u32,
    /// 50 or 75
    pub deemphasis_us: u32,
}

impl Band {
    /// Into the band; a frequency that is not on it goes to its nearer end
    pub fn clamp(&self, khz: u32) -> u32 {
        khz.clamp(self.low_khz, self.high_khz)
    }

    /// A step up, past the top to the bottom
    pub fn step_up(&self, khz: u32) -> u32 {
        let next = khz + self.step_khz;
        if next > self.high_khz { self.low_khz } else { next }
    }

    /// A step down, past the bottom to the top
    pub fn step_down(&self, khz: u32) -> u32 {
        match khz.checked_sub(self.step_khz) {
            Some(next) if next >= self.low_khz => next,
            _ => self.high_khz,
        }
    }

    /// How many stations the band has room for
    pub fn channels(&self) -> u32 {
        (self.high_khz - self.low_khz) / self.step_khz + 1
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Region {
    /// Most of the world
    World,
    /// ITU Region 2, Korea and the Philippines: odd tenths of a MHz, 75 us
    Americas,
    Japan,
}

/// Countries on the Americas' band: ITU Region 2, South Korea and the
/// Philippines
const AMERICAS_COUNTRIES: &[&str] = &[
    "US", "CA", "MX", "GT", "BZ", "SV", "HN", "NI", "CR", "PA", "CU", "JM", "HT", "DO", "PR",
    "BS", "BB", "TT", "AG", "DM", "GD", "KN", "LC", "VC", "AI", "AW", "BM", "BQ", "CW", "KY",
    "MS", "SX", "TC", "VG", "VI", "GP", "MQ", "BL", "MF", "PM", "CO", "VE", "GY", "SR", "GF",
    "EC", "PE", "BO", "BR", "PY", "UY", "AR", "CL", "FK", "GL", "KR", "PH",
];

impl Region {
    pub const ALL: [Region; 3] = [Region::World, Region::Americas, Region::Japan];

    pub fn band(self) -> Band {
        match self {
            Region::World => Band { low_khz: 87_500, high_khz: 108_000, step_khz: 100, deemphasis_us: 50 },
            Region::Americas => Band { low_khz: 87_500, high_khz: 107_900, step_khz: 200, deemphasis_us: 75 },
            Region::Japan => Band { low_khz: 76_000, high_khz: 95_000, step_khz: 100, deemphasis_us: 50 },
        }
    }

    /// What it is kept as
    pub fn id(self) -> &'static str {
        match self {
            Region::World => "world",
            Region::Americas => "americas",
            Region::Japan => "japan",
        }
    }

    pub fn from_id(id: &str) -> Option<Region> {
        Region::ALL.into_iter().find(|r| r.id() == id)
    }

    pub fn for_country(country: &str) -> Region {
        if country == "JP" {
            Region::Japan
        } else if AMERICAS_COUNTRIES.contains(&country) {
            Region::Americas
        } else {
            Region::World
        }
    }

    /// The country's the system is in: by the time zone, else by the
    /// language; the world's if neither says
    pub fn detect() -> Region {
        let country = system_zone()
            .and_then(|zone| {
                ["zone1970.tab", "zone.tab"].iter().find_map(|tab| {
                    let tab = std::fs::read_to_string(Path::new("/usr/share/zoneinfo").join(tab)).ok()?;
                    country_of_zone(&zone, &tab)
                })
            })
            .or_else(|| {
                ["LC_ALL", "LC_MESSAGES", "LANG"]
                    .iter()
                    .filter_map(|v| std::env::var(v).ok())
                    .find(|v| !v.is_empty())
                    .and_then(|locale| country_of_locale(&locale))
            });
        country.map_or(Region::World, |c| Region::for_country(&c))
    }
}

/// The time zone's name: TZ, else where /etc/localtime points
pub fn system_zone() -> Option<String> {
    if let Ok(tz) = std::env::var("TZ") {
        let tz = tz.trim_start_matches(':');
        if !tz.is_empty() {
            return zone_of_path(tz).or_else(|| Some(tz.to_string()));
        }
    }
    let target = std::fs::read_link("/etc/localtime").ok()?;
    zone_of_path(target.to_str()?)
}

/// "/usr/share/zoneinfo/Europe/Moscow" is "Europe/Moscow"
fn zone_of_path(path: &str) -> Option<String> {
    path.rsplit_once("zoneinfo/").map(|(_, zone)| zone.to_string())
}

/// The country of a zone, by a zone1970.tab or zone.tab: the first of the
/// countries a line has for it
pub fn country_of_zone(zone: &str, tab: &str) -> Option<String> {
    tab.lines()
        .filter(|l| !l.starts_with('#'))
        .map(|l| l.split('\t').collect::<Vec<_>>())
        .find(|f| f.len() >= 3 && f[2] == zone)
        .and_then(|f| f[0].split(',').next())
        .filter(|c| c.len() == 2)
        .map(str::to_string)
}

/// "ru_RU.UTF-8" is "RU"
pub fn country_of_locale(locale: &str) -> Option<String> {
    let (_, rest) = locale.split_once('_')?;
    let country: String = rest.chars().take_while(|c| c.is_ascii_alphabetic()).collect();
    (country.len() == 2).then(|| country.to_ascii_uppercase())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn steps_wrap_round_the_band() {
        let b = Region::World.band();
        assert_eq!(b.step_up(102_000), 102_100);
        assert_eq!(b.step_up(108_000), 87_500);
        assert_eq!(b.step_down(87_500), 108_000);
        assert_eq!(b.step_down(87_600), 87_500);
        let a = Region::Americas.band();
        assert_eq!(a.step_up(107_900), 87_500);
        assert_eq!(a.step_down(87_500), 107_900);
    }

    #[test]
    fn clamp_and_channels() {
        let j = Region::Japan.band();
        assert_eq!(j.clamp(102_000), 95_000);
        assert_eq!(j.clamp(70_000), 76_000);
        assert_eq!(Region::World.band().channels(), 206);
        assert_eq!(Region::Americas.band().channels(), 103);
    }

    #[test]
    fn ids_both_ways() {
        for r in Region::ALL {
            assert_eq!(Region::from_id(r.id()), Some(r));
        }
        assert_eq!(Region::from_id("oirt"), None);
    }

    #[test]
    fn countries() {
        assert_eq!(Region::for_country("JP"), Region::Japan);
        assert_eq!(Region::for_country("US"), Region::Americas);
        assert_eq!(Region::for_country("KR"), Region::Americas);
        assert_eq!(Region::for_country("RU"), Region::World);
        assert_eq!(Region::for_country("CY"), Region::World);
    }

    #[test]
    fn zone_tab() {
        let tab = "# comment\nRU\t+5545+03735\tEurope/Moscow\tMSK+00\nCA,US\t+4043-07400\tAmerica/Toronto\n";
        assert_eq!(country_of_zone("Europe/Moscow", tab), Some("RU".into()));
        assert_eq!(country_of_zone("America/Toronto", tab), Some("CA".into()));
        assert_eq!(country_of_zone("GMT", tab), None);
    }

    #[test]
    fn locales() {
        assert_eq!(country_of_locale("ru_RU.UTF-8"), Some("RU".into()));
        assert_eq!(country_of_locale("en_us"), Some("US".into()));
        assert_eq!(country_of_locale("C.UTF-8"), None);
        assert_eq!(country_of_locale("C"), None);
    }

    #[test]
    fn zone_of_a_path() {
        assert_eq!(zone_of_path("/usr/share/zoneinfo/Europe/Moscow"), Some("Europe/Moscow".into()));
        assert_eq!(zone_of_path("../usr/share/zoneinfo/GMT"), Some("GMT".into()));
        assert_eq!(zone_of_path("UTC"), None);
    }
}
