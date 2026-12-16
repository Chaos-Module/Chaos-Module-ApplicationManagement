// SPDX-License-Identifier: Apache-2.0
//! A selection lives only as long as its catalog revision. UI labels and
//! filtered row numbers are never used as application identities.
use core::cmp::min;

const EXCLUDED: u32 = 2;
const READ_ONLY: u32 = 4 | 8;

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct Selection {
    revision: [u32; 8],
    available: u64,
    chosen: u64,
    count: u32,
    first: u32,
    batch_first: u32,
}
const PAGE: u32 = 7;
impl Selection {
    pub fn refresh(&mut self, revision: [u32; 8], flags: &[u32]) {
        if self.revision != revision {
            self.chosen = 0;
            self.revision = revision;
        }
        self.count = min(flags.len(), 64) as u32;
        self.available = 0;
        for (i, flags) in flags.iter().take(64).enumerate() {
            if flags & (READ_ONLY | EXCLUDED) == 0 {
                self.available |= 1 << i;
            }
        }
        self.chosen &= self.available;
        self.first = min(self.first, self.count.saturating_sub(1) / PAGE * PAGE);
        self.batch_first = min(
            self.batch_first,
            self.available.count_ones().saturating_sub(1) / PAGE * PAGE,
        );
    }
    fn toggle(&mut self, i: u32) -> bool {
        if i >= self.count || self.available & (1 << i) == 0 {
            return false;
        }
        self.chosen ^= 1 << i;
        true
    }
    fn all(&mut self) {
        self.chosen = if self.available == self.chosen {
            0
        } else {
            self.available
        };
    }
    fn turn(&mut self, next: bool, batch: bool) -> u32 {
        let (first, count) = if batch {
            (&mut self.batch_first, self.available.count_ones())
        } else {
            (&mut self.first, self.count)
        };
        if next {
            if *first + PAGE < count {
                *first += PAGE;
            }
        } else {
            *first = first.saturating_sub(PAGE);
        }
        *first
    }
    // Filtering changes visual positions only. Every action still names the
    // validated source index, including items above bit 31.
    fn batch_item(&self, pos: u32) -> i32 {
        if pos >= self.available.count_ones() {
            return -22;
        }
        let mut flags = self.available;
        for _ in 0..pos {
            flags &= flags - 1;
        }
        flags.trailing_zeros() as i32
    }
    fn command(&mut self, op: u32, index: u32) -> i32 {
        match op {
            0 => self.chosen.count_ones() as i32,
            1 => self.available.count_ones() as i32,
            2 => i32::from(self.toggle(index)),
            3 => {
                self.all();
                0
            }
            4 => {
                self.chosen = 0;
                self.batch_first = 0;
                0
            }
            5 => self.turn(index != 0, false) as i32,
            6 => self.first as i32,
            7 => min(self.first + PAGE, self.count) as i32,
            8 => i32::from(index < 64 && self.chosen & (1 << index) != 0),
            9 => i32::from(index < 64 && self.available & (1 << index) != 0),
            10 => self.turn(index != 0, true) as i32,
            11 => self.batch_first as i32,
            12 => min(self.batch_first + PAGE, self.available.count_ones()) as i32,
            13 => self.batch_item(index),
            _ => -22,
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn stable_across_pages_but_never_across_revisions() {
        let mut s = Selection::default();
        let mut flags = [0; 64];
        flags[1] = EXCLUDED;
        flags[9] = 4;
        flags[52] = 8;
        s.refresh([12; 8], &flags);
        for i in [1, 9, 52, 64, u32::MAX] {
            assert!(!s.toggle(i));
        }
        assert!(s.toggle(63));
        s.turn(true, false);
        assert_eq!(s.first, 7);
        s.refresh([12; 8], &flags);
        assert_eq!(s.chosen, 1 << 63);
        s.all();
        assert_eq!(s.chosen.count_ones(), 61);
        s.all();
        assert_eq!(s.chosen, 0);
        for _ in 0..22 {
            s.turn(true, false);
        }
        assert_eq!(s.first, 63);
        assert_eq!(s.command(7, 0), 64);
        s.all();
        s.refresh([13; 8], &flags[..2]);
        assert_eq!((s.chosen, s.first), (0, 0));
    }
    #[test]
    fn filtered_paging_keeps_source_indices_and_main_bookmark() {
        let mut s = Selection::default();
        let mut flags = [EXCLUDED; 64];
        for i in [0, 2, 3, 7, 9, 32, 54, 63] {
            flags[i] = 0;
        }
        s.refresh([7; 8], &flags);
        assert_eq!(s.turn(true, false), 7);
        assert_eq!(s.command(4, 0), 0);
        assert_eq!(s.batch_item(5), 32);
        assert_eq!(s.turn(true, true), 7);
        assert_eq!(s.batch_item(s.batch_first), 63);
        assert_eq!(s.batch_item(8), -22);
        s.refresh([8; 8], &flags[..54]);
        assert_eq!((s.first, s.batch_first), (7, 0));
    }
    #[test]
    fn exact_page_navigation_and_empty_set() {
        let mut s = Selection::default();
        s.refresh([1; 8], &[]);
        s.all();
        assert_eq!(s.command(0, 0), 0);
        assert_eq!(s.command(5, 1), 0);
        s.refresh([2; 8], &[0; 14]);
        assert_eq!(s.command(5, 1), 7);
        assert_eq!(s.command(5, 1), 7);
        assert_eq!(s.command(2, 7), 1);
        assert_eq!(s.command(8, 7), 1);
        assert_eq!(s.command(5, 0), 0);
        assert_eq!(s.command(8, 7), 1);
        s.refresh([2; 8], &[EXCLUDED; 14]);
        assert_eq!(s.command(0, 0), 0);
    }
}

#[no_mangle]
pub unsafe extern "C" fn app_refresh(
    s: *mut Selection,
    revision: *const [u32; 8],
    flags: *const u32,
    n: u32,
) -> i32 {
    if s.is_null() || revision.is_null() || flags.is_null() || n > 64 {
        return -22;
    }
    (*s).refresh(*revision, core::slice::from_raw_parts(flags, n as usize));
    0
}
#[no_mangle]
pub unsafe extern "C" fn app_select(s: *mut Selection, op: u32, index: u32) -> i32 {
    if s.is_null() {
        return -22;
    }
    (*s).command(op, index)
}
