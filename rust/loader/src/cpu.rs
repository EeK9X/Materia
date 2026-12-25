//! CPU options: process priority, and keeping the game on the V-Cache cores of a dual-CCD X3D processor.

use crate::config::config;
use crate::logln;
use windows::Win32::System::SystemInformation::{
    GetLogicalProcessorInformationEx, RelationCache, SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX,
};
use windows::Win32::System::Threading::{
    GetCurrentProcess, GetProcessAffinityMask, HIGH_PRIORITY_CLASS, SetPriorityClass, SetProcessAffinityMask,
};

/// One L3 cache and the logical processors that share it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct L3 {
    bytes: u32,
    group: u16,
    processors: usize,
}

/// The V-Cache CCD's L3, or why nothing changes. Acts only when the L3 sizes differ (one CCD has the stacked cache).
fn pick_v_cache(caches: &[L3]) -> Result<&L3, &'static str> {
    let largest = caches.iter().max_by_key(|c| c.bytes);
    let (Some(big), Some(small)) = (largest, caches.iter().map(|c| c.bytes).min()) else {
        return Err("one L3 cache; CCD affinity not needed");
    };
    if caches.len() < 2 {
        Err("one L3 cache; CCD affinity not needed")
    } else if big.bytes == small {
        Err("equal L3 caches (no V-Cache CCD); affinity unchanged")
    } else if caches.iter().filter(|c| c.bytes == big.bytes).count() > 1 {
        Err("more than one large L3; affinity unchanged")
    } else if big.group != 0 {
        Err("V-Cache CCD is outside processor group 0; affinity unchanged")
    } else {
        Ok(big)
    }
}

/// Reads the L3 caches from GetLogicalProcessorInformationEx's records (SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX with a
/// CACHE_RELATIONSHIP).
fn l3_caches(mut records: &[u8]) -> Vec<L3> {
    fn field<const N: usize>(record: &[u8], at: usize) -> Option<[u8; N]> {
        record.get(at..at + N)?.try_into().ok()
    }
    let mut caches = Vec::new();
    while let Some(size) = field(records, 4).map(u32::from_le_bytes)
        && let Some((record, rest)) = records.split_at_checked(size as usize)
        && !record.is_empty()
    {
        let is_cache = field(record, 0).map(i32::from_le_bytes) == Some(RelationCache.0);
        if is_cache
            && record.get(8) == Some(&3)
            && let (Some(bytes), Some(mask), Some(group)) = (field(record, 12), field(record, 40), field(record, 48))
        {
            caches.push(L3 {
                bytes: u32::from_le_bytes(bytes),
                group: u16::from_le_bytes(group),
                processors: usize::from_le_bytes(mask),
            });
        }
        records = rest;
    }
    caches
}

fn cache_records() -> Vec<u8> {
    let mut size = 0;
    // SAFETY: without a buffer the call only tells the size; the buffer of the second call has that size and the
    // records' alignment (8).
    unsafe {
        let _ = GetLogicalProcessorInformationEx(RelationCache, None, &mut size);
        let mut buffer = vec![0u64; (size as usize).div_ceil(8)];
        let records = buffer.as_mut_ptr().cast::<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>();
        if size == 0 || GetLogicalProcessorInformationEx(RelationCache, Some(records), &mut size).is_err() {
            return Vec::new();
        }
        buffer.iter().flat_map(|n| n.to_ne_bytes()).take(size as usize).collect()
    }
}

pub fn apply() {
    let set = |ok: bool| if ok { "set" } else { "FAILED" };
    // SAFETY: a handle that is always valid.
    let process = unsafe { GetCurrentProcess() };
    if let Some(class) = config().priority {
        // SAFETY: our own process and a priority class.
        let ok = unsafe { SetPriorityClass(process, class) }.is_ok();
        let name = if class == HIGH_PRIORITY_CLASS { "High" } else { "AboveNormal" };
        logln!("cpu: process priority {name} -> {}", set(ok));
    }
    if !config().cache_ccd_affinity {
        return;
    }
    let caches = l3_caches(&cache_records());
    let cache = match pick_v_cache(&caches) {
        Ok(cache) => cache,
        Err(why) => return logln!("cpu: {why}"),
    };
    let (mut ours, mut system) = (0, 0);
    // SAFETY: our own process; the masks are only filled in.
    let _ = unsafe { GetProcessAffinityMask(process, &mut ours, &mut system) };
    let wanted = cache.processors & system;
    if wanted != 0 {
        // SAFETY: our own process, and processors the system has.
        let ok = unsafe { SetProcessAffinityMask(process, wanted) }.is_ok();
        let megabytes = cache.bytes >> 20;
        logln!("cpu: V-Cache CCD found ({megabytes} MB L3); affinity 0x{wanted:X} -> {}", set(ok));
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const fn l3(megabytes: u32, group: u16, processors: usize) -> L3 {
        L3 { bytes: megabytes << 20, group, processors }
    }

    #[test]
    fn v_cache_ccd() {
        let (big, small) = (l3(96, 0, 0xFFFF), l3(32, 0, 0xFFFF_0000));
        assert_eq!(pick_v_cache(&[big, small]), Ok(&big), "7950X3D layout picks the 96 MB CCD");
        assert_eq!(pick_v_cache(&[small, big]), Ok(&big), "V-Cache on the second CCD is found");
        assert!(pick_v_cache(&[small, small]).is_err(), "plain dual-CCD: no change");
        assert!(pick_v_cache(&[big]).is_err(), "single CCD: no change");
        assert!(pick_v_cache(&[big, big]).is_err(), "two V-Cache CCDs: no change");
        assert!(pick_v_cache(&[big, big, small]).is_err(), "more than one large L3: no change");
        assert!(pick_v_cache(&[l3(96, 1, 1), small]).is_err(), "outside processor group 0: no change");
        assert!(pick_v_cache(&[]).is_err());
    }

    #[test]
    fn reads_records_and_stops_at_damage() {
        let record = |level: u8, cache: L3| {
            let mut r = vec![0u8; 80];
            r[0..4].copy_from_slice(&RelationCache.0.to_le_bytes());
            r[4..8].copy_from_slice(&80u32.to_le_bytes());
            r[8] = level;
            r[12..16].copy_from_slice(&cache.bytes.to_le_bytes());
            r[40..48].copy_from_slice(&cache.processors.to_le_bytes());
            r[48..50].copy_from_slice(&cache.group.to_le_bytes());
            r
        };
        let (big, small) = (l3(96, 0, 0xFF), l3(32, 1, 0xFF00));
        let mut records = [record(2, small), record(3, big), record(3, small)].concat();
        assert_eq!(l3_caches(&records), [big, small]);
        records.extend([0; 7]);
        assert_eq!(l3_caches(&records), [big, small], "a cut-off record");
        records.extend([0; 90]);
        assert_eq!(l3_caches(&records), [big, small], "a record without a size ends the list");
        l3_caches(&cache_records()); // this PC's own
    }
}
