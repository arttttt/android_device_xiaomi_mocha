//! What turns one list, sorted by a key, into another: the rows to insert,
//! update and remove, so that a list widget changes only where its stations
//! did, rather than being made anew each time one is found.

use std::cmp::Ordering;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Edit {
    /// The new list's item `from` goes in at `at`
    Insert { at: usize, from: usize },
    /// The item at `at` becomes the new list's `from`
    Update { at: usize, from: usize },
    Remove { at: usize },
}

/// The edits, in order, each at a position in the list as the edits before
/// it have left it. Both lists are sorted by key, each key once.
pub fn edits<T: PartialEq, K: Ord>(old: &[T], new: &[T], key: impl Fn(&T) -> K) -> Vec<Edit> {
    let mut out = Vec::new();
    let (mut i, mut j, mut at) = (0, 0, 0);
    loop {
        match (old.get(i), new.get(j)) {
            (Some(o), Some(n)) => match key(o).cmp(&key(n)) {
                Ordering::Less => {
                    out.push(Edit::Remove { at });
                    i += 1;
                }
                Ordering::Greater => {
                    out.push(Edit::Insert { at, from: j });
                    j += 1;
                    at += 1;
                }
                Ordering::Equal => {
                    if o != n {
                        out.push(Edit::Update { at, from: j });
                    }
                    i += 1;
                    j += 1;
                    at += 1;
                }
            },
            (Some(_), None) => {
                out.push(Edit::Remove { at });
                i += 1;
            }
            (None, Some(_)) => {
                out.push(Edit::Insert { at, from: j });
                j += 1;
                at += 1;
            }
            (None, None) => return out,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The edits done to the old list, as the widget does them
    fn applied(old: &[(u32, &'static str)], new: &[(u32, &'static str)]) -> Vec<(u32, &'static str)> {
        let mut list = old.to_vec();
        for edit in edits(old, new, |t| t.0) {
            match edit {
                Edit::Insert { at, from } => list.insert(at, new[from]),
                Edit::Update { at, from } => list[at] = new[from],
                Edit::Remove { at } => {
                    list.remove(at);
                }
            }
        }
        list
    }

    #[test]
    fn the_edits_make_the_new_list() {
        type List = &'static [(u32, &'static str)];
        let cases: [(List, List); 6] = [
            (&[], &[(1, "a"), (2, "b")]),
            (&[(1, "a"), (2, "b")], &[]),
            (&[(1, "a"), (3, "c")], &[(1, "a"), (2, "b"), (3, "c"), (4, "d")]),
            (&[(1, "a"), (2, "b"), (3, "c")], &[(2, "B")]),
            (&[(1, "a"), (5, "e")], &[(0, "z"), (3, "c"), (5, "E"), (9, "i")]),
            (&[(1, "a"), (2, "b")], &[(1, "a"), (2, "b")]),
        ];
        for (old, new) in cases {
            assert_eq!(applied(old, new), new, "{old:?} -> {new:?}");
        }
    }

    #[test]
    fn a_station_found_is_one_insert() {
        let old = [(88, "x"), (95, "y")];
        let new = [(88, "x"), (91, "w"), (95, "y")];
        assert_eq!(edits(&old, &new, |t| t.0), [Edit::Insert { at: 1, from: 1 }]);
    }

    #[test]
    fn what_did_not_change_is_left_alone() {
        let list = [(88, "x"), (95, "y")];
        assert!(edits(&list, &list, |t| t.0).is_empty());
        let marked = [(88, "x"), (95, "Y")];
        assert_eq!(edits(&list, &marked, |t| t.0), [Edit::Update { at: 1, from: 1 }]);
    }
}
