//! A stand-in game image, laid out from the loader's own signature table. Every host slot becomes a "function": each
//! signature's fixed bytes at its offset (`Signature::host`), the rip-relative operands wired to stand-in globals and
//! strings, a function table (.pdata, with one function in two chunks) and a CVar vtable. It lets the scanner, the
//! checks and the hooks run without the game, and it fails when two signatures of the table contradict each other.

use crate::game;
use crate::sigs::{Kind, Pattern, SIGNATURES, Slot, signatures_of};
use crate::win::Ptr;
use windows::Win32::System::Memory::{MEM_COMMIT, MEM_RESERVE, PAGE_EXECUTE_READWRITE, VirtualAlloc};

const TEXT: usize = 0x1000;
const TEXT_SIZE: usize = 0x20000;
const RDATA: usize = 0x30000;
pub const DATA: usize = 0x40000;
const PDATA: usize = 0x50000;
const SECTION: usize = 0x8000;
const SIZE: usize = 0x60000;

pub const G_ENGINE: usize = DATA + 0x100;
pub const G_SETRES: usize = DATA + 0x108;
pub const G_MANAGER: usize = DATA + 0x110;
pub const G_OTHER: usize = DATA + 0x180;
const R_MAXFPS: usize = RDATA + 0x100;
const R_VSYNC: usize = RDATA + 0x140;
const R_OTHER_NAME: usize = RDATA + 0x180;
pub const R_WF: usize = RDATA + 0x1C0;
const R_UNWIND: usize = RDATA + 0x200;
pub const R_VTABLE: usize = RDATA + 0x400;
pub const R_FREE: usize = RDATA + 0x600;

/// Two functions no slot names: the first call in the CVar's Set, and a decoy.
const CAN_CHANGE: usize = Slot::COUNT;
pub const DECOY: usize = Slot::COUNT + 1;
const HOSTS: usize = Slot::COUNT + 2;

/// Bytes of the game that no signature covers but the loader reads.
const EXTRA: [(usize, usize, &str); 2] = [
    (Slot::CVarSet as usize, 0x31, "48 39 75 68"), // cmp [rbp+68h],rsi: the value's offset
    (CAN_CHANGE, 0x00, "8B 69 18 44 8B FA 81 E5 00 00 00 FF C3"), // mov ebp,[rcx+18h] ... and ebp,0FF000000h: the flags'
];

pub struct StandIn {
    memory: *mut u8,
    /// Bytes that a signature fixed.
    fixed: Vec<bool>,
    /// Each host's function, relative to the image.
    start: [usize; HOSTS],
    size: [usize; HOSTS],
    pub clashes: usize,
}

impl StandIn {
    pub fn new(stamp: u32) -> Self {
        // SAFETY: new memory; it is never freed, because hooks and globals keep pointing into it.
        let memory = unsafe { VirtualAlloc(None, SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE) };
        assert!(!memory.is_null());
        let mut s =
            Self { memory: memory.cast(), fixed: vec![false; SIZE], start: [0; HOSTS], size: [0; HOSTS], clashes: 0 };
        s.fill(TEXT, 0xCC, TEXT_SIZE);
        s.headers(stamp);
        let functions = s.lay_out_functions();
        s.put32(0x80 + 0x18 + 0x70 + 3 * 8, PDATA as u32);
        s.put32(0x80 + 0x18 + 0x74 + 3 * 8, functions as u32 * 12);
        s.write_signatures();
        s
    }

    fn headers(&mut self, stamp: u32) {
        const NT: usize = 0x80;
        self.put(0, b"MZ");
        self.put32(0x3C, NT as u32);
        self.put(NT, b"PE\0\0\x64\x86\x04\x00");
        self.put32(NT + 8, stamp);
        self.put(NT + 0x14, &[0xF0, 0]);
        self.put(NT + 0x18, &[0x0B, 0x02]);
        self.put32(NT + 0x18 + 0x38, SIZE as u32);
        let sections: [(&[u8], usize, usize); 4] = [
            (b".text", TEXT, TEXT_SIZE),
            (b".rdata", RDATA, SECTION),
            (b".data", DATA, SECTION),
            (b".pdata", PDATA, 0x1000),
        ];
        for (i, (name, start, size)) in sections.into_iter().enumerate() {
            let header = NT + 0x108 + i * 0x28;
            self.put(header, name);
            self.put32(header + 8, size as u32);
            self.put32(header + 0xC, start as u32);
        }
    }

    /// Gives every host room for the signatures it holds; returns the number of function table entries.
    fn lay_out_functions(&mut self) -> usize {
        let own = SIGNATURES.iter().map(|s| (s.host.0 as usize, s.host.1, s.pattern));
        for (host, at, pattern) in own.chain(EXTRA) {
            self.size[host] = self.size[host].max(at + Pattern::compile(pattern).unwrap().len());
        }
        self.size[Slot::FindSite as usize] = 0xC0;
        self.size[DECOY] = 0x80;
        self.put32(R_UNWIND, 1); // UNWIND_INFO: version 1, no flags, no codes
        let (mut at, mut entries) = (TEXT + 0x100, 0);
        for host in 0..HOSTS {
            if self.size[host] == 0 {
                continue;
            }
            let size = (self.size[host] + 0x18) & !0xF;
            (self.start[host], self.size[host]) = (at, size);
            self.fill(at, 0x90, size);
            self.put(at + size - 1, &[0xC3]);
            let mut entry = |s: &mut Self, begin: usize, end: usize, unwind: usize| {
                s.put32s(PDATA + entries * 12, &[begin as u32, end as u32, unwind as u32]);
                entries += 1;
            };
            if host == Slot::CVarSet as usize {
                // two chunks, like the game's: the second chained to the first
                let chained = R_UNWIND + 0x20;
                self.put32s(chained, &[0x21, at as u32, at as u32 + 0x22, R_UNWIND as u32]);
                entry(self, at, at + 0x22, R_UNWIND);
                entry(self, at + 0x22, at + size, chained);
            } else {
                entry(self, at, at + size, R_UNWIND);
            }
            at += size + 0x40;
        }
        entries
    }

    /// The signatures' bytes, then their operands.
    fn write_signatures(&mut self) {
        for s in SIGNATURES.iter().filter(|s| !matches!(s.kind, Kind::Sites { .. })) {
            self.overlay(self.at(s.host.0) + s.host.1, s.pattern);
        }
        for (host, at, pattern) in EXTRA {
            self.overlay(self.start[host] + at, pattern);
        }
        for s in &SIGNATURES {
            if let Kind::Rip(operand, next) = s.kind {
                let at = self.at(s.host.0) + s.host.1;
                let target = match s.slot {
                    Slot::GEngine => G_ENGINE,
                    Slot::SetRes => G_SETRES,
                    Slot::FindSite => G_MANAGER,
                    Slot::WindowMode => R_WF,
                    slot => self.at(slot),
                };
                self.rel32(at + operand, at + next, target);
            }
        }
        let set = self.at(Slot::CVarSet);
        self.rel32(set + 0x16, set + 0x1A, self.start[CAN_CHANGE]); // the first call in Set
        self.put_wide(R_MAXFPS, game::PROBE_CVARS[0]);
        self.put_wide(R_VSYNC, game::PROBE_CVARS[1]);
        self.put_wide(R_OTHER_NAME, "r.Other");
        self.put_wide(R_WF, "wf");
        // three call sites that count, and one that looks up another CVar
        for (i, name) in [R_MAXFPS, R_VSYNC, R_VSYNC, R_OTHER_NAME].into_iter().enumerate() {
            let at = self.at(Slot::FindSite) + i * 0x20;
            self.overlay(at, signatures_of(Slot::FindSite).next().unwrap().1.pattern);
            self.rel32(at + 3, at + 7, G_MANAGER);
            self.rel32(at + 13, at + 17, name);
        }
        for i in 0..16 {
            let function = self.at(if i == 12 { Slot::CVarSet } else { Slot::ConstructObject });
            self.put64(R_VTABLE + i * 8, self.address(function));
        }
    }

    /// A slot's function, relative to the image.
    pub fn at(&self, slot: Slot) -> usize {
        self.start[slot as usize]
    }
    pub fn decoy(&self) -> usize {
        self.start[DECOY]
    }
    pub fn size(&self, host: usize) -> usize {
        self.size[host]
    }
    pub fn address(&self, rva: usize) -> usize {
        self.memory as usize + rva
    }
    /// The same as a pointer for the hooks.
    pub fn object(&self, rva: usize) -> Ptr {
        self.address(rva) as Ptr
    }

    pub fn get<const N: usize>(&self, rva: usize) -> [u8; N] {
        assert!(rva + N <= SIZE);
        // SAFETY: inside our own memory (checked).
        unsafe { self.memory.add(rva).cast::<[u8; N]>().read() }
    }
    pub fn get64(&self, rva: usize) -> usize {
        usize::from_ne_bytes(self.get(rva))
    }
    pub fn put(&mut self, rva: usize, bytes: &[u8]) {
        assert!(rva + bytes.len() <= SIZE);
        // SAFETY: inside our own memory (checked).
        unsafe { std::ptr::copy_nonoverlapping(bytes.as_ptr(), self.memory.add(rva), bytes.len()) };
    }
    pub fn put32(&mut self, rva: usize, value: u32) {
        self.put(rva, &value.to_le_bytes());
    }
    fn put32s(&mut self, rva: usize, values: &[u32]) {
        values.iter().enumerate().for_each(|(i, v)| self.put32(rva + i * 4, *v));
    }
    pub fn put64(&mut self, rva: usize, value: usize) {
        self.put(rva, &value.to_le_bytes());
    }
    pub fn put_wide(&mut self, rva: usize, text: &str) {
        crate::win::wide(text).iter().enumerate().for_each(|(i, c)| self.put(rva + i * 2, &c.to_le_bytes()));
    }
    pub fn fill(&mut self, rva: usize, byte: u8, count: usize) {
        self.put(rva, &vec![byte; count]);
    }
    /// A rip-relative operand.
    pub fn rel32(&mut self, at: usize, next: usize, target: usize) {
        self.put32(at, (target as u32).wrapping_sub(next as u32));
    }
    /// Flips bits of one byte.
    pub fn flip(&mut self, rva: usize, bits: u8) {
        let [byte] = self.get(rva);
        self.put(rva, &[byte ^ bits]);
    }

    /// Writes a pattern's fixed bytes and counts the ones an earlier pattern wanted otherwise.
    pub fn overlay(&mut self, rva: usize, pattern: &str) {
        for (i, (value, mask)) in Pattern::compile(pattern).unwrap().bytes().iter().enumerate() {
            if *mask != 0 {
                let clash = self.fixed[rva + i] && self.get(rva + i) != [*value];
                self.clashes += usize::from(clash);
                self.put(rva + i, &[*value]);
                self.fixed[rva + i] = true;
            }
        }
    }

    /// The function is gone.
    pub fn wipe(&mut self, slot: Slot) {
        self.fill(self.at(slot), 0xCC, self.size(slot as usize));
    }

    /// A changed prologue that still decodes: the first instruction uses another register.
    pub fn new_prologue(&mut self, slot: Slot) {
        let at = self.at(slot);
        self.flip(at, if matches!(self.get(at), [0x48 | 0x4C]) { 0x04 } else { 0x01 });
    }

    /// True when MinHook's jump stands at the start of the function.
    pub fn hooked(&self, slot: Slot) -> bool {
        self.get(self.at(slot)) == [0xE9]
    }
}
