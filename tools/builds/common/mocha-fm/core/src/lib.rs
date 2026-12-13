//! The FM radio of the Xiaomi Mi Pad without a face: the tuner the kernel's
//! Broadcom driver gives as a V4L2 radio, `/dev/radio0`, the RDS it reads
//! out, the bands of the world's regions, and the stations the user keeps.
//! [`worker::Worker`] owns the tuner on a thread of its own; an app tells
//! it what to do and hears back as [`worker::Event`]s.

pub mod keeper;
pub mod rds;
pub mod region;
pub mod route;
pub mod stations;
pub mod tuner;
pub mod v4l2;
pub mod worker;

#[cfg(any(test, feature = "fake"))]
pub mod fake;

/// A frequency in kHz as people read it: 102000 is "102.0"
pub fn format_mhz(khz: u32) -> String {
    let tenths = (khz + 50) / 100;
    format!("{}.{}", tenths / 10, tenths % 10)
}

#[cfg(test)]
mod tests {
    use super::format_mhz;

    #[test]
    fn mhz_to_a_tenth() {
        assert_eq!(format_mhz(102_000), "102.0");
        assert_eq!(format_mhz(87_500), "87.5");
        assert_eq!(format_mhz(107_900), "107.9");
        assert_eq!(format_mhz(76_000), "76.0");
    }
}
