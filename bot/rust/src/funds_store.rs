//! Compatible with the 256-byte per-house ForecastStore v1 slots.
use std::{
    ptr,
    sync::atomic::{fence, AtomicU32, Ordering},
};
use windows_sys::Win32::{
    Foundation::{CloseHandle, INVALID_HANDLE_VALUE},
    System::{Memory::*, SystemInformation::GetTickCount64},
};
const SLOT: usize = 256;
const HOUSES: usize = 32;
const BODY: usize = 144;
const NAME: &str = "RA2AI.CashForecast.v1";
#[derive(Clone, Debug, PartialEq)]
pub struct Entry {
    pub house: u32,
    pub frame: u32,
    pub horizon: u32,
    pub first: Option<u32>,
    pub numbers: [f64; 10],
    pub source: String,
}
pub struct Store {
    handle:windows_sys::Win32::Foundation::HANDLE,
    base: *mut u8,
    write: bool,
}
impl Drop for Store {
    fn drop(&mut self) {
        unsafe {
            UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS {
                Value: self.base.cast(),
            });
            CloseHandle(self.handle);
        }
    }
}
// The installed main reader is CPython 3.12. On Windows its monotonic()
// is GetTickCount64, which has a different origin from Instant.
fn now() -> f64 {
    unsafe { GetTickCount64() as f64 / 1000. }
}
impl Store {
    pub fn live(testing: bool) -> Option<Self> {
        if testing {
            Self::open(&format!("{NAME}.isolated.{}", std::process::id()), true)
        } else {
            Self::open(NAME, true)
        }
    }
    fn open(key: &str, write: bool) -> Option<Self> {
        let wide: Vec<u16> = key.encode_utf16().chain(Some(0)).collect();
        unsafe {
            let handle = if write {
                CreateFileMappingW(
                    INVALID_HANDLE_VALUE,
                    ptr::null(),
                    PAGE_READWRITE,
                    0,
                    (HOUSES * SLOT) as u32,
                    wide.as_ptr(),
                )
            } else {
                OpenFileMappingW(FILE_MAP_READ, 0, wide.as_ptr())
            };
            if handle.is_null() {
                return None;
            }
            let view = MapViewOfFile(
                handle,
                if write {
                    FILE_MAP_READ | FILE_MAP_WRITE
                } else {
                    FILE_MAP_READ
                },
                0,
                0,
                HOUSES * SLOT,
            );
            if view.Value.is_null() {
                CloseHandle(handle);
                return None;
            }
            Some(Self {
                handle,
                base: view.Value.cast(),
                write,
            })
        }
    }
    fn slot(&self, index: i32) -> Option<(&AtomicU32, *mut u8)> {
        if !(0..HOUSES as i32).contains(&index) {
            return None;
        }
        // Mapped views are page-aligned and every slot starts on a 256-byte boundary.
        unsafe {
            let start = self.base.add(index as usize * SLOT);
            Some((&*start.cast::<AtomicU32>(), start.add(4)))
        }
    }
    pub fn publish(&self, seat: i32, ptr: u32, session: u64, entry: &Entry) -> bool {
        self.publish_at(seat, ptr, session, entry, now())
    }
    fn publish_at(&self, seat: i32, ptr: u32, session: u64, entry: &Entry, time: f64) -> bool {
        if !self.write
            || session == 0
            || entry.house != ptr
            || !entry.numbers.iter().all(|n| n.is_finite())
            || entry.frame > i32::MAX as u32
            || entry.horizon > i32::MAX as u32
            || entry.first.is_some_and(|v| v > i32::MAX as u32)
        {
            return false;
        }
        let Some((sequence, body)) = self.slot(seat) else {
            return false;
        };
        let mut data = [0u8; BODY];
        data[..4].copy_from_slice(b"CF01");
        data[4..8].copy_from_slice(&1u32.to_le_bytes());
        data[8..16].copy_from_slice(&session.to_le_bytes());
        for (i, v) in [
            std::process::id(),
            seat as u32,
            ptr,
            entry.frame,
            entry.horizon,
            entry.first.unwrap_or(u32::MAX),
        ]
        .into_iter()
        .enumerate()
        {
            data[16 + i * 4..20 + i * 4].copy_from_slice(&v.to_le_bytes());
        }
        for (i, v) in std::iter::once(time).chain(entry.numbers).enumerate() {
            data[40 + i * 8..48 + i * 8].copy_from_slice(&v.to_le_bytes());
        }
        for (dst, ch) in data[128..143].iter_mut().zip(entry.source.chars()) {
            *dst = if ch.is_ascii() { ch as u8 } else { b'?' };
        }
        let odd = sequence.load(Ordering::Relaxed).wrapping_add(1) | 1;
        sequence.store(odd, Ordering::SeqCst);
        // Single writer per house. Commit only after all bytes have been copied.
        unsafe {
            ptr::copy_nonoverlapping(data.as_ptr(), body, BODY);
        }
        sequence.store(odd.wrapping_add(1), Ordering::Release);
        true
    }
    pub fn read(&self, seat: i32, house: u32, session: u64, frame: u32) -> Option<Entry> {
        self.read_at(seat, house, session, frame, 1260, now())
    }
    fn read_at(
        &self,
        seat: i32,
        house: u32,
        session: u64,
        frame: u32,
        horizon: u32,
        time: f64,
    ) -> Option<Entry> {
        if session == 0 {
            return None;
        }
        let (seq, body) = self.slot(seat)?;
        for _ in 0..2 {
            let before = seq.load(Ordering::Acquire);
            if before & 1 != 0 {
                return None;
            }
            let mut data = [0u8; BODY];
            unsafe {
                ptr::copy_nonoverlapping(body, data.as_mut_ptr(), BODY);
            }
            fence(Ordering::SeqCst);
            if seq.load(Ordering::Acquire) != before {
                continue;
            }
            let word = |i: usize| u32::from_le_bytes(data[i..i + 4].try_into().unwrap());
            let number = |i: usize| f64::from_le_bytes(data[i..i + 8].try_into().unwrap());
            let observed = word(28);
            let sid = u64::from_le_bytes(data[8..16].try_into().unwrap());
            if &data[..4] != b"CF01"
                || word(4) != 1
                || sid != session
                || word(20) != seat as u32
                || word(24) != house
                || word(32) != horizon
                || !(0.0..=10.0).contains(&(time - number(40)))
                || !(-30..=120).contains(&(i64::from(frame) - i64::from(observed)))
            {
                return None;
            }
            let numbers = std::array::from_fn(|i| number(48 + i * 8));
            if !numbers.iter().all(|n| n.is_finite()) {
                return None;
            }
            let first = word(36) as i32;
            return Some(Entry {
                house,
                frame: observed,
                horizon,
                first: (first >= 0).then_some(first as u32),
                numbers,
                source: String::from_utf8_lossy(&data[128..])
                    .trim_end_matches('\0')
                    .to_string(),
            });
        }
        None
    }
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    const SESSION: u64 = 0xfedcba9876543210;
    const HOUSE: u32 = 0xf1234567;
    pub(crate) fn sample() -> Entry {
        Entry {
            house: HOUSE,
            frame: 300,
            horizon: 1260,
            first: Some(750),
            source: "budget".into(),
            numbers: [
                3000.,
                1735.125,
                500.,
                42.,
                2000.,
                3264.875,
                2000. / 1260.,
                3264.875 / 1260.,
                0.8,
                15.,
            ],
        }
    }
    #[test]
    fn cash_mapping_concurrent_readers() {
        let key = format!(
            "{NAME}.test.{}.{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        );
        assert!(Store::open(&key, false).is_none());
        let w = Store::open(&key, true).unwrap();
        let r = Store::open(&key, false).unwrap();
        let mut entry = sample();
        let read = |seat, house, session, frame, horizon, stamp| {
            r.read_at(seat, house, session, frame, horizon, stamp)
        };
        let live = || read(2, HOUSE, SESSION, 300, 1260, 100.);
        let publish = |e: &Entry| w.publish_at(2, HOUSE, SESSION, e, 100.);
        assert_eq!(live(), None);
        assert!(w.publish(2, HOUSE, SESSION, &entry));
        assert_eq!(r.read(2, HOUSE, SESSION, 300), Some(entry.clone()));
        assert!(!r.publish(2, HOUSE, SESSION, &entry));
        assert!(publish(&entry));
        assert_eq!(live(), Some(entry.clone()));
        assert!(!w.publish(2, HOUSE, 0, &entry));
        assert!(!w.publish(2, 42, SESSION, &entry));
        for session in [0, SESSION + 1] {
            assert!(read(2, HOUSE, session, 300, 1260, 100.).is_none());
        }
        for idx in [1, 32, -1] {
            assert!(read(idx, HOUSE, SESSION, 300, 1260, 100.).is_none());
        }
        assert!(read(2, 42, SESSION, 300, 1260, 100.).is_none());
        assert!(read(2, HOUSE, SESSION, 300, 630, 100.).is_none());
        for (frame, want) in [(420, true), (421, false), (270, true), (269, false)] {
            assert_eq!(read(2, HOUSE, SESSION, frame, 1260, 100.).is_some(), want);
        }
        for (clock, want) in [(110., true), (110.01, false), (99.99, false)] {
            assert_eq!(read(2, HOUSE, SESSION, 300, 1260, clock).is_some(), want);
        }
        w.slot(2).unwrap().0.fetch_or(1, Ordering::SeqCst);
        assert_eq!(live(), None);
        entry.numbers[1] = 19.;
        assert!(publish(&entry));
        assert_eq!(live(), Some(entry.clone()));
        entry.numbers[1] = f64::NAN;
        assert!(!publish(&entry));
        assert_eq!(live().unwrap().numbers[1], 19.);
        entry = sample();
        let mut other = entry.clone();
        other.house = 99;
        other.numbers[1] = 900.;
        let mut last = entry.clone();
        last.house = 55;
        last.first = None;
        last.source = "warming".into();
        assert!(publish(&entry));
        assert!(w.publish_at(3, 99, SESSION, &other, 100.));
        assert!(w.publish_at(31, 55, SESSION, &last, 100.));
        assert_eq!(live(), Some(entry.clone()));
        assert_eq!(read(3, 99, SESSION, 300, 1260, 100.), Some(other.clone()));
        assert_eq!(read(31, 55, SESSION, 300, 1260, 100.), Some(last.clone()));
        assert!(read(4, 100, SESSION, 300, 1260, 100.).is_none());
        if let Some(root) = std::env::var_os("NX_EVIDENCE") {
            let path = std::path::PathBuf::from(root).join("cash");
            let bytes = unsafe { std::slice::from_raw_parts(w.base, HOUSES * SLOT) };
            std::fs::write(path.join("rust.store"), bytes).unwrap();
            let reference = std::fs::read(path.join("ref.store")).unwrap();
            assert_eq!(reference.len(), HOUSES * SLOT);
            unsafe {
                ptr::copy_nonoverlapping(reference.as_ptr(), w.base, reference.len());
            }
            assert_eq!(live(), Some(entry));
            assert_eq!(read(3, 99, SESSION, 300, 1260, 100.), Some(other));
            assert_eq!(read(31, 55, SESSION, 300, 1260, 100.), Some(last));
            eprintln!(
                "32 slots x 256 bytes, reference records read at 2, 3 and 31; exported rust.store"
            );
        }
    }
}
