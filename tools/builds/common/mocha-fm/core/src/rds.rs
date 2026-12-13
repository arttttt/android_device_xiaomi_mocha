// Copyright (C) 2026 Artem Bambalov
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

//! RDS as the driver reads it out: blocks put together into groups, and
//! from the groups the station's identity (PI), its name (PS, or the long
//! one, Long PS), the radio text (RT, or the enhanced one, eRT), its
//! alternative frequencies and flags. This is the Android FM library's
//! (android_hardware_broadcom_fm, fmradio.v4l2-fm: v4l2_fm.c and
//! rds_text.c) for this app.
//!
//! A text's segment is taken at once from a group the chip received clean.
//! From one with a block the chip corrected, only once the same bytes came
//! twice: the chip's correction (of up to 3 bits) is wrong often enough to
//! show garbage -- on weak stations here, wrong letters and bytes such as
//! 0xa2 and 0xea where clean groups only ever carried ASCII -- and the same
//! wrong correction twice is not to be had. Throwing such groups away would
//! leave a weak station without text: most of them are right.

/// The station name's length, in characters
pub const PS_LENGTH: usize = 8;
/// The radio text's, in 2A groups
pub const RT_LENGTH: usize = 64;
/// eRT: 32 segments of 4
const TEXT_MAX_BYTES: usize = 128;
const TEXT_MAX_SEGMENTS: usize = 32;
/// The open data application of eRT
const ODA_ERT: u16 = 0x6552;
const MAX_AFS: usize = 25;

/// The RDS character table (EN 50067 Annex E, the one table IEC 62106 has
/// kept), 0x80..0xff; checked against the RDS Forum's table and redsea's
/// (src/text/rdsstring.cc), which has 0x8d and 0x9d wrong (beta and g with
/// caron, for sharp s and g with breve). 0x20..0x7e are taken as ASCII: the
/// table has a few signs of its own there (currency sign for $, a bar for
/// ^...) that encoders, ASCII ones, do not mean.
const EBU_HIGH: [&str; 128] = [
    "á", "à", "é", "è", "í", "ì", "ó", "ò", "ú", "ù", "Ñ", "Ç", "Ş", "ß", "¡", "Ĳ",
    "â", "ä", "ê", "ë", "î", "ï", "ô", "ö", "û", "ü", "ñ", "ç", "ş", "ğ", "ı", "ĳ",
    "ª", "α", "©", "‰", "Ğ", "ě", "ň", "ő", "π", "€", "£", "$", "←", "↑", "→", "↓",
    "º", "¹", "²", "³", "±", "İ", "ń", "ű", "µ", "¿", "÷", "°", "¼", "½", "¾", "§",
    "Á", "À", "É", "È", "Í", "Ì", "Ó", "Ò", "Ú", "Ù", "Ř", "Č", "Š", "Ž", "Ð", "Ŀ",
    "Â", "Ä", "Ê", "Ë", "Î", "Ï", "Ô", "Ö", "Û", "Ü", "ř", "č", "š", "ž", "đ", "ŀ",
    "Ã", "Å", "Æ", "Œ", "ŷ", "Ý", "Õ", "Ø", "Þ", "Ŋ", "Ŕ", "Ć", "Ś", "Ź", "Ŧ", "ð",
    "ã", "å", "æ", "œ", "ŵ", "ý", "õ", "ø", "þ", "ŋ", "ŕ", "ć", "ś", "ź", "ŧ", " ",
];

/// How a text's bytes are coded
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Charset {
    /// The RDS character table (EBU G0)
    Basic,
    Utf8,
    /// Big endian
    Ucs2,
}

/// A text put together from its segments
#[derive(Clone)]
pub struct RdsText {
    /// Bytes the text may have
    size: usize,
    /// Bytes a segment
    per: usize,
    /// May end early, at a 0x0d
    terminated: bool,
    raw: [u8; TEXT_MAX_BYTES],
    /// Segments taken, a bit each
    have: u32,
    /// Up to the 0x0d, if one was seen
    len: Option<usize>,
    cand: [[u8; 4]; TEXT_MAX_SEGMENTS],
    /// Segments with a candidate
    cand_have: u32,
}

impl RdsText {
    pub fn new(size: usize, per: usize, terminated: bool) -> Self {
        let mut t = RdsText {
            size,
            per,
            terminated,
            raw: [b' '; TEXT_MAX_BYTES],
            have: 0,
            len: None,
            cand: [[0; 4]; TEXT_MAX_SEGMENTS],
            cand_have: 0,
        };
        t.clear();
        t
    }

    /// Start again: a new text
    pub fn clear(&mut self) {
        self.raw.fill(b' ');
        self.have = 0;
        self.cand_have = 0;
        self.len = None;
    }

    /// Takes the segments in again from the start, keeping the bytes: a
    /// name may change, segment by segment
    fn restart(&mut self) {
        self.have = 0;
    }

    /// The text's bytes as they stand, up to its end
    pub fn bytes(&self) -> &[u8] {
        &self.raw[..self.len.unwrap_or(self.size)]
    }

    /// One segment's bytes, from a group the chip received clean, or with a
    /// corrected block (suspect). True once every segment of the text is in.
    pub fn put(&mut self, seg: usize, bytes: &[u8], suspect: bool) -> bool {
        let per = self.per;
        if seg >= TEXT_MAX_SEGMENTS || (seg + 1) * per > self.size || bytes.len() < per {
            return false;
        }
        let bit = 1u32 << seg;

        if suspect && (self.cand_have & bit == 0 || self.cand[seg][..per] != bytes[..per]) {
            self.cand[seg][..per].copy_from_slice(&bytes[..per]);
            self.cand_have |= bit;
            return false;
        }
        self.cand_have &= !bit;

        for (i, &b) in bytes[..per].iter().enumerate() {
            let n = seg * per + i;
            if self.terminated && b == 0x0d {
                self.len = Some(n);
                break;
            }
            if self.len == Some(n) {
                // the end moved on
                self.len = None;
            }
            self.raw[n] = b;
        }
        self.have |= bit;

        // complete: every segment up to the end, or all of them
        let segs = match self.len {
            Some(len) => len / per + 1,
            None => self.size / per,
        };
        let need = if segs >= 32 { u32::MAX } else { (1u32 << segs) - 1 };
        self.have & need == need
    }
}

/// Length of the UTF-8 sequence at the start of `b`, or 0 if it is not one
fn utf8_seq(b: &[u8]) -> usize {
    let len = match b[0] {
        0x00..=0x7f => return 1,
        0xc2..=0xdf => 2,
        0xe0..=0xef => 3,
        0xf0..=0xf4 => 4,
        _ => return 0,
    };
    if len > b.len() || b[1..len].iter().any(|&c| c & 0xc0 != 0x80) {
        return 0;
    }
    len
}

/// Valid UTF-8 with something beyond ASCII in it
fn looks_utf8(b: &[u8]) -> bool {
    let (mut i, mut wide) = (0, false);
    while i < b.len() {
        let len = utf8_seq(&b[i..]);
        if len == 0 {
            return false;
        }
        wide |= len > 1;
        i += len;
    }
    wide
}

/// A text's bytes in a charset as a string, trailing blanks off. Text in
/// the basic table that is valid UTF-8 with characters beyond ASCII is
/// taken as UTF-8: some stations send it so.
pub fn to_string(b: &[u8], charset: Charset) -> String {
    let charset = if charset == Charset::Basic && looks_utf8(b) {
        Charset::Utf8
    } else {
        charset
    };
    let mut out = String::with_capacity(b.len());

    match charset {
        Charset::Basic => {
            for &c in b {
                match c {
                    0x80.. => out.push_str(EBU_HIGH[usize::from(c - 0x80)]),
                    0x20..=0x7e => out.push(char::from(c)),
                    _ => out.push(' '),
                }
            }
        }
        Charset::Utf8 => {
            let mut i = 0;
            while i < b.len() {
                let len = utf8_seq(&b[i..]);
                if len == 0 {
                    out.push('?');
                    i += 1;
                    continue;
                }
                if len == 1 && b[i] < 0x20 {
                    out.push(' ');
                } else {
                    // what the lead byte allows and Rust does not
                    // (surrogates, overlong forms) is not a character
                    match std::str::from_utf8(&b[i..i + len]) {
                        Ok(s) => out.push_str(s),
                        Err(_) => out.push('?'),
                    }
                }
                i += len;
            }
        }
        Charset::Ucs2 => {
            for pair in b.as_chunks::<2>().0 {
                let cp = u32::from(pair[0]) << 8 | u32::from(pair[1]);
                if cp == 0x0d {
                    break;
                }
                out.push(match cp {
                    // half a pair: not UCS-2
                    0xd800..=0xdfff => '?',
                    0..=0x1f => ' ',
                    _ => char::from_u32(cp).unwrap_or('?'),
                });
            }
        }
    }

    out.truncate(out.trim_end_matches(' ').len());
    out
}

/// What the station sends, as far as it came in
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct RdsInfo {
    /// The station's identity, once two groups running agreed on it
    pub pi: Option<u16>,
    /// Its name: the long one if it sends one
    pub ps: String,
    /// The radio text: the enhanced one if it sends one
    pub rt: String,
    /// Programme type
    pub pty: u8,
    /// Traffic programme, traffic announcement, music (or speech)
    pub tp: bool,
    pub ta: bool,
    pub ms: bool,
    /// Alternative frequencies, kHz
    pub afs: Vec<u32>,
}

/// What changed since it was last asked
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Changes {
    pub pi: bool,
    pub ps: bool,
    pub rt: bool,
    pub af: bool,
}

impl Changes {
    pub fn any(&self) -> bool {
        self.pi || self.ps || self.rt || self.af
    }
}

/// RDS put together, block by block, as the driver reads it out
pub struct RdsDecoder {
    /// The group being put together: 4 blocks of [lsb, msb]
    group: [u8; 8],
    /// The block expected, 0..3
    next_block: usize,
    /// The group's blocks the chip corrected, a bit each
    corrected: u8,
    /// Bytes of a block that a read cut short
    carry: Vec<u8>,

    ps: RdsText,
    long_ps: RdsText,
    rt: RdsText,
    ert: RdsText,
    /// The RT A/B flag: a change is a new text
    rt_ab: Option<u8>,
    /// A change seen in a corrected group
    ab_cand: Option<u8>,
    /// eRT's group, type << 1 | B
    ert_group: Option<u8>,
    ert_charset: Charset,

    ps_out: String,
    long_ps_out: String,
    rt_out: String,
    ert_out: String,
    ps_pub: String,
    rt_pub: String,

    afs: Vec<u32>,
    /// The last group's
    pi: u16,
    /// Published: seen in two groups running
    pi_out: u16,
    pty: u8,
    tp: bool,
    ta: bool,
    ms: bool,
    changed: Changes,
}

impl Default for RdsDecoder {
    fn default() -> Self {
        Self::new()
    }
}

impl RdsDecoder {
    pub fn new() -> Self {
        RdsDecoder {
            group: [0; 8],
            next_block: 0,
            corrected: 0,
            carry: Vec::with_capacity(3),
            ps: RdsText::new(PS_LENGTH, 2, false),
            long_ps: RdsText::new(32, 4, true),
            rt: RdsText::new(RT_LENGTH, 4, true),
            ert: RdsText::new(TEXT_MAX_BYTES, 4, true),
            rt_ab: None,
            ab_cand: None,
            ert_group: None,
            ert_charset: Charset::Ucs2,
            ps_out: String::new(),
            long_ps_out: String::new(),
            rt_out: String::new(),
            ert_out: String::new(),
            ps_pub: String::new(),
            rt_pub: String::new(),
            afs: Vec::new(),
            pi: 0,
            pi_out: 0,
            pty: 0,
            tp: false,
            ta: false,
            ms: false,
            changed: Changes::default(),
        }
    }

    /// A new frequency: whatever was gathered was another station's
    pub fn reset(&mut self) {
        *self = Self::new();
    }

    /// Bytes as the driver reads them out, three a block; a block a read
    /// cut short is finished by the next
    pub fn feed(&mut self, bytes: &[u8]) {
        let mut rest = bytes;
        if !self.carry.is_empty() {
            let take = (3 - self.carry.len()).min(rest.len());
            self.carry.extend_from_slice(&rest[..take]);
            rest = &rest[take..];
            if self.carry.len() < 3 {
                return;
            }
            let b = std::mem::take(&mut self.carry);
            self.block(b[0], b[1], b[2]);
        }
        let (blocks, cut) = rest.as_chunks::<3>();
        for b in blocks {
            self.block(b[0], b[1], b[2]);
        }
        self.carry.extend_from_slice(cut);
    }

    /// What changed since the last call
    pub fn take_changes(&mut self) -> Changes {
        std::mem::take(&mut self.changed)
    }

    pub fn info(&self) -> RdsInfo {
        RdsInfo {
            pi: (self.pi_out != 0).then_some(self.pi_out),
            ps: self.ps_pub.clone(),
            rt: self.rt_pub.clone(),
            pty: self.pty,
            tp: self.tp,
            ta: self.ta,
            ms: self.ms,
            afs: self.afs.clone(),
        }
    }

    /// One block: [lsb, msb, its number and flags]
    fn block(&mut self, lsb: u8, msb: u8, info: u8) {
        let mut block = usize::from(info & 0x07);

        // uncorrectable, or not a block of the four
        if info & 0x80 != 0 || block == 7 {
            self.next_block = 0;
            return;
        }
        if block == 4 {
            // C' is C
            block = 2;
        }
        if block > 3 {
            // E: not RDS
            return;
        }
        // a group starts again at A; anything else breaks it
        if block != self.next_block && block != 0 {
            self.next_block = 0;
            return;
        }

        if block == 0 {
            self.corrected = 0;
        }
        if info & 0x40 != 0 {
            self.corrected |= 1 << block;
        }
        self.group[block * 2] = lsb;
        self.group[block * 2 + 1] = msb;
        self.next_block = block + 1;

        if self.next_block == 4 {
            self.next_block = 0;
            self.take_group();
            self.publish();
        }
    }

    /// One whole group: blocks A..D
    fn take_group(&mut self) {
        let g = self.group;
        let kind = g[3] >> 4;
        let version_b = (g[3] >> 3) & 1 == 1;
        let code = (kind << 1) | u8::from(version_b);
        // a text's bytes are in blocks B (its segment) and C, D
        let suspect = self.corrected & 0x0e != 0;
        // blocks C and D, in order
        let c = [g[5], g[4], g[7], g[6]];

        // the station's identity: taken once two groups agree, an errored
        // block A otherwise giving another station's code
        let pi = u16::from(g[1]) << 8 | u16::from(g[0]);
        if self.pi == pi && pi != self.pi_out {
            self.pi_out = pi;
            self.changed.pi = true;
        }
        self.pi = pi;
        self.tp = (g[3] >> 2) & 1 == 1;
        self.pty = ((g[3] & 0x03) << 3) | (g[2] >> 5);

        if self.ert_group == Some(code) {
            // eRT: 32 segments of 4 bytes
            if self.ert.put(usize::from(g[2] & 0x1f), &c, suspect) {
                self.ert_out = to_string(self.ert.bytes(), self.ert_charset);
            }
            return;
        }

        match kind {
            // 0A/0B: PS, TA/MS, AF
            0 => {
                self.ta = (g[2] >> 4) & 1 == 1;
                self.ms = (g[2] >> 3) & 1 == 1;
                if self.ps.put(usize::from(g[2] & 0x03), &c[2..], suspect) {
                    self.ps_out = to_string(self.ps.bytes(), Charset::Basic);
                    self.ps.restart();
                }
                if !version_b && self.corrected & 0x04 == 0 {
                    self.add_af(g[5]);
                    self.add_af(g[4]);
                }
            }
            // 2A/2B: radio text
            2 => self.take_rt(&g, &c, version_b, suspect),
            // 3A: an open data application
            3 => {
                if !version_b && !suspect && (u16::from(g[7]) << 8 | u16::from(g[6])) == ODA_ERT {
                    self.ert_group = Some(g[2] & 0x1f);
                    self.ert_charset = if g[4] & 0x01 != 0 { Charset::Utf8 } else { Charset::Ucs2 };
                }
            }
            // 15A: Long PS, UTF-8
            15 if !version_b => self.take_long_ps(usize::from(g[2] & 0x07), &c, suspect),
            _ => {}
        }
    }

    fn take_long_ps(&mut self, seg: usize, c: &[u8; 4], suspect: bool) {
        if self.long_ps.put(seg, c, suspect) {
            self.long_ps_out = to_string(self.long_ps.bytes(), Charset::Utf8);
        }
    }

    fn take_rt(&mut self, g: &[u8; 8], c: &[u8; 4], version_b: bool, suspect: bool) {
        let ab = (g[2] >> 4) & 1;
        // characters per segment
        let per = if version_b { 2 } else { 4 };
        let size = RT_LENGTH / (4 / per);

        if self.rt_ab != Some(ab) {
            // new text: start again -- on a flag from a corrected block B,
            // only once it came twice
            if self.corrected & 0x02 != 0 && self.ab_cand != Some(ab) {
                self.ab_cand = Some(ab);
                return;
            }
            self.rt_ab = Some(ab);
            self.ab_cand = None;
            self.rt = RdsText::new(size, per, true);
        } else if per != self.rt.per {
            self.rt = RdsText::new(size, per, true);
        }
        let bytes = if version_b { &c[2..] } else { &c[..] };
        if self.rt.put(usize::from(g[2] & 0x0f), bytes, suspect) {
            self.rt_out = to_string(self.rt.bytes(), Charset::Basic);
        }
    }

    /// AF codes 1..204 are 87.6..107.9 MHz; anything else is not a
    /// frequency (fillers, counts, LF/MF)
    fn add_af(&mut self, code: u8) {
        if !(1..=204).contains(&code) {
            return;
        }
        let khz = 87_500 + u32::from(code) * 100;
        if !self.afs.contains(&khz) && self.afs.len() < MAX_AFS {
            self.afs.push(khz);
            self.changed.af = true;
        }
    }

    /// What the app gets: the long and enhanced forms if the station sends
    /// them
    fn publish(&mut self) {
        let ps = if self.long_ps_out.is_empty() { &self.ps_out } else { &self.long_ps_out };
        if *ps != self.ps_pub {
            self.ps_pub = ps.clone();
            self.changed.ps = true;
        }
        let rt = if self.ert_out.is_empty() { &self.rt_out } else { &self.ert_out };
        if *rt != self.rt_pub {
            self.rt_pub = rt.clone();
            self.changed.rt = true;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::fake::{block_b, group, ps_groups, rt_groups};

    #[test]
    fn basic_charset() {
        assert_eq!(to_string(b"RADIO 1 ", Charset::Basic), "RADIO 1");
        assert_eq!(to_string(&[0x80, b'b', 0x8d], Charset::Basic), "ábß");
        assert_eq!(to_string(&[b'a', 0x01, 0x7f, b'b'], Charset::Basic), "a  b");
    }

    #[test]
    fn basic_that_is_utf8_is_taken_as_utf8() {
        assert_eq!(to_string("Радио".as_bytes(), Charset::Basic), "Радио");
        // ASCII alone stays the table's
        assert_eq!(to_string(b"Radio", Charset::Basic), "Radio");
    }

    #[test]
    fn utf8_charset() {
        assert_eq!(to_string(&[b'a', 0xff, b'b'], Charset::Utf8), "a?b");
        assert_eq!(to_string(&[b'a', 0x0a, b'b'], Charset::Utf8), "a b");
        // a surrogate, which C let through
        assert_eq!(to_string(&[0xed, 0xa0, 0x80], Charset::Utf8), "?");
    }

    #[test]
    fn ucs2_charset() {
        let b = [0x04, 0x20, 0x00, 0x41, 0x00, 0x0d, 0x00, 0x42];
        assert_eq!(to_string(&b, Charset::Ucs2), "РA");
        assert_eq!(to_string(&[0xd8, 0x00], Charset::Ucs2), "?");
    }

    #[test]
    fn text_complete_once_every_segment_is_in() {
        let mut t = RdsText::new(PS_LENGTH, 2, false);
        assert!(!t.put(0, b"RA", false));
        assert!(!t.put(2, b"O ", false));
        assert!(!t.put(1, b"DI", false));
        assert!(t.put(3, b"1 ", false));
        assert_eq!(t.bytes(), b"RADIO 1 ");
    }

    #[test]
    fn suspect_segment_needs_to_come_twice() {
        let mut t = RdsText::new(4, 2, false);
        assert!(!t.put(0, b"AB", false));
        assert!(!t.put(1, b"CD", true));
        assert!(!t.put(1, b"CX", true));
        assert!(t.put(1, b"CX", true));
        assert_eq!(t.bytes(), b"ABCX");
    }

    #[test]
    fn text_ends_at_carriage_return() {
        let mut t = RdsText::new(RT_LENGTH, 4, true);
        assert!(!t.put(0, b"HELL", false));
        assert!(t.put(1, b"O\rxx", false));
        assert_eq!(t.bytes(), b"HELLO");
        // the end moves on when the text grows past it
        assert!(!t.put(1, b"O WO", false));
        assert_eq!(t.bytes().len(), RT_LENGTH);
    }

    #[test]
    fn segment_out_of_range_is_ignored() {
        let mut t = RdsText::new(PS_LENGTH, 2, false);
        assert!(!t.put(4, b"XX", false));
        assert!(!t.put(40, b"XX", false));
    }

    #[test]
    fn station_name_and_pi() {
        let mut d = RdsDecoder::new();
        d.feed(&ps_groups(0x7201, b"RADIO 1 "));
        let info = d.info();
        assert_eq!(info.ps, "RADIO 1");
        assert_eq!(info.pi, Some(0x7201));
        let ch = d.take_changes();
        assert!(ch.ps && ch.pi);
        assert!(!d.take_changes().any());
    }

    #[test]
    fn pi_needs_two_groups_running() {
        let mut d = RdsDecoder::new();
        d.feed(&group(0x1234, 0, 0, 0, 0));
        assert_eq!(d.info().pi, None);
        d.feed(&group(0x4321, 0, 0, 0, 0));
        assert_eq!(d.info().pi, None);
        d.feed(&group(0x4321, 0, 0, 0, 0));
        assert_eq!(d.info().pi, Some(0x4321));
    }

    #[test]
    fn radio_text_and_ab_flag() {
        let mut d = RdsDecoder::new();
        d.feed(&rt_groups(0x7201, 0, b"HELLO\r", 0));
        assert_eq!(d.info().rt, "HELLO");
        // a new text: the old one's segments are gone
        d.feed(&rt_groups(0x7201, 1, b"BYE\r", 0));
        assert_eq!(d.info().rt, "BYE");
    }

    #[test]
    fn ab_flag_from_a_corrected_block_needs_to_come_twice() {
        let mut d = RdsDecoder::new();
        d.feed(&rt_groups(0x7201, 0, b"ONE\r", 0));
        assert_eq!(d.info().rt, "ONE");
        // block B corrected, once: not a new text yet
        let mut g = rt_groups(0x7201, 1, b"TWO\r", 0b0010);
        d.feed(&g);
        assert_eq!(d.info().rt, "ONE");
        // twice, and its segment twice: taken
        g.extend(rt_groups(0x7201, 1, b"TWO\r", 0b0010));
        d.feed(&g);
        assert_eq!(d.info().rt, "TWO");
    }

    #[test]
    fn alternative_frequencies() {
        let mut d = RdsDecoder::new();
        // 0A, block C: AF codes 1 (87.6) and 205 (a filler)
        d.feed(&group(0x7201, block_b(0, false, 0), 0x01cd, 0x2020, 0));
        d.feed(&group(0x7201, block_b(0, false, 1), 0x6401, 0x2020, 0));
        assert_eq!(d.info().afs, vec![87_600, 97_500]);
        // block C corrected: not taken
        d.feed(&group(0x7201, block_b(0, false, 2), 0x0203, 0x2020, 0b0100));
        assert_eq!(d.info().afs, vec![87_600, 97_500]);
    }

    #[test]
    fn long_ps_before_ps() {
        let mut d = RdsDecoder::new();
        d.feed(&ps_groups(0x7201, b"RADIO 1 "));
        let name = "Радио Один\r".as_bytes();
        let mut bytes = [b' '; 32];
        bytes[..name.len()].copy_from_slice(name);
        for seg in 0..8u16 {
            let s = &bytes[seg as usize * 4..seg as usize * 4 + 4];
            d.feed(&group(
                0x7201,
                block_b(15, false, seg),
                u16::from(s[0]) << 8 | u16::from(s[1]),
                u16::from(s[2]) << 8 | u16::from(s[3]),
                0,
            ));
        }
        assert_eq!(d.info().ps, "Радио Один");
    }

    #[test]
    fn enhanced_radio_text() {
        let mut d = RdsDecoder::new();
        // 3A: eRT on group 12A (code 24), UTF-8
        d.feed(&group(0x7201, block_b(3, false, 24), 0x0001, ODA_ERT, 0));
        d.feed(&rt_groups(0x7201, 0, b"PLAIN\r", 0));
        let text = "Привет\r".as_bytes();
        let mut bytes = [b' '; 16];
        bytes[..text.len()].copy_from_slice(text);
        for seg in 0..4u16 {
            let s = &bytes[seg as usize * 4..seg as usize * 4 + 4];
            d.feed(&group(
                0x7201,
                block_b(12, false, seg),
                u16::from(s[0]) << 8 | u16::from(s[1]),
                u16::from(s[2]) << 8 | u16::from(s[3]),
                0,
            ));
        }
        assert_eq!(d.info().rt, "Привет");
    }

    #[test]
    fn uncorrectable_block_breaks_the_group() {
        let mut d = RdsDecoder::new();
        let mut bytes = ps_groups(0x7201, b"RADIO 1 ");
        // the last group's block C uncorrectable
        let n = bytes.len();
        bytes[n - 4] |= 0x80;
        d.feed(&bytes);
        assert_eq!(d.info().ps, "");
    }

    #[test]
    fn blocks_cut_across_reads() {
        let mut d = RdsDecoder::new();
        let bytes = ps_groups(0x7201, b"RADIO 1 ");
        for chunk in bytes.chunks(5) {
            d.feed(chunk);
        }
        assert_eq!(d.info().ps, "RADIO 1");
    }

    #[test]
    fn reset_forgets_the_station() {
        let mut d = RdsDecoder::new();
        d.feed(&ps_groups(0x7201, b"RADIO 1 "));
        d.reset();
        assert_eq!(d.info(), RdsInfo::default());
    }
}
