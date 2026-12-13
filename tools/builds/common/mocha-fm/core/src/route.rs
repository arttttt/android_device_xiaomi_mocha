//! Where FM plays, as the audio HAL's ports say it in PulseAudio: the
//! droid sink's ports are the HAL's output devices, and the FM patch goes
//! to the active one. Headphones are the radio's antenna: FM plays only
//! with them in, on them or, if the user asks, on the speaker.

/// The droid sink's port for the speaker
pub const SPEAKER: &str = "output-speaker";
/// Its ports for headphones, with a microphone and without
pub const WIRED: [&str; 2] = ["output-wired_headset", "output-wired_headphone"];

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Port {
    pub name: String,
    /// Plugged in, as the jack says
    pub available: bool,
}

/// The headphones' port, if they are in
pub fn headphones(ports: &[Port]) -> Option<&str> {
    WIRED
        .into_iter()
        .find(|w| ports.iter().any(|p| p.available && p.name == *w))
}

/// The port FM should play on: the speaker if the user asked for it, else
/// the headphones; None if it cannot play (no headphones, no antenna)
pub fn fm_port(ports: &[Port], speaker: bool) -> Option<&str> {
    let phones = headphones(ports)?;
    if speaker && ports.iter().any(|p| p.name == SPEAKER) { Some(SPEAKER) } else { Some(phones) }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn ports(wired: Option<&str>) -> Vec<Port> {
        [SPEAKER, WIRED[0], WIRED[1], "output-parking"]
            .iter()
            .map(|n| Port { name: n.to_string(), available: *n == SPEAKER || Some(*n) == wired })
            .collect()
    }

    #[test]
    fn headphones_are_found_by_the_jack() {
        assert_eq!(headphones(&ports(None)), None);
        assert_eq!(headphones(&ports(Some(WIRED[1]))), Some(WIRED[1]));
        assert_eq!(headphones(&ports(Some(WIRED[0]))), Some(WIRED[0]));
    }

    #[test]
    fn fm_needs_the_antenna() {
        assert_eq!(fm_port(&ports(None), false), None);
        assert_eq!(fm_port(&ports(None), true), None);
        assert_eq!(fm_port(&ports(Some(WIRED[1])), false), Some(WIRED[1]));
        assert_eq!(fm_port(&ports(Some(WIRED[1])), true), Some(SPEAKER));
    }
}
