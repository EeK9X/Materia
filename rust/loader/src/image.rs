//! The game's exe in memory: its sections, function table and imports, checked reads, and patches.

use crate::win::{Ptr, Published};
use std::ffi::{CStr, c_void};
use std::mem::size_of;
use std::ops::Range;
use windows::Win32::System::Diagnostics::Debug::FlushInstructionCache;
use windows::Win32::System::Memory::{
    MEM_COMMIT, MEMORY_BASIC_INFORMATION, PAGE_EXECUTE_READWRITE, PAGE_GUARD, PAGE_NOACCESS, PAGE_PROTECTION_FLAGS,
    VirtualProtect, VirtualQuery,
};
use windows::Win32::System::Threading::GetCurrentProcess;

/// One entry of the function table (.pdata). Addresses are relative to the image's base.
#[derive(Clone, Copy, Debug)]
#[repr(C)]
pub struct Function {
    pub begin: u32,
    pub end: u32,
    unwind: u32,
}

/// All addresses are absolute.
#[derive(Clone, Debug)]
pub struct Image {
    pub base: usize,
    pub end: usize,
    /// TimeDateStamp: names the game's build.
    pub stamp: u32,
    pub text: Range<usize>,
    pub rdata: Range<usize>,
    /// Empty when there is no .data section; then the whole image counts.
    pub data: Range<usize>,
    functions: usize,
    function_count: usize,
}

impl Image {
    pub const NONE: Self =
        Self { base: 0, end: 0, stamp: 0, text: 0..0, rdata: 0..0, data: 0..0, functions: 0, function_count: 0 };

    /// Covers all memory, so that objects of the tests count as the engine's.
    #[cfg(test)]
    pub fn everything() -> Self {
        let all = 1..usize::MAX;
        Self { end: usize::MAX, text: all.clone(), rdata: all.clone(), data: all, ..Self::NONE }
    }
}

static NONE: Image = Image::NONE;
static IMAGE: Published<Image> = Published::new(&NONE);

/// The game's image, `Image::NONE` before it is parsed.
pub fn image() -> &'static Image {
    IMAGE.get()
}

pub fn set_image(image: Image) {
    IMAGE.set(image);
}

/// Plain numbers and structs of them.
///
/// # Safety
/// Implement it only for types where every bit pattern is a value.
pub unsafe trait Plain: Copy {}
macro_rules! plain {
    ($($t:ty)*) => { $(
        // SAFETY: a number, or a struct of numbers without padding.
        unsafe impl Plain for $t {}
    )* };
}
plain!(u8 u16 u32 i32 usize Function);

/// True when `len` bytes at `at` are committed memory that can be read.
pub fn readable(at: usize, len: usize) -> bool {
    let mut info = MEMORY_BASIC_INFORMATION::default();
    // SAFETY: the call accepts any address and only fills in `info`.
    let got = unsafe { VirtualQuery(Some(at as *const c_void), &mut info, size_of::<MEMORY_BASIC_INFORMATION>()) };
    got != 0
        && info.State == MEM_COMMIT
        && info.Protect.0 & PAGE_GUARD.0 == 0
        && info.Protect.0 & 0xFF != PAGE_NOACCESS.0
        && at.checked_add(len).is_some_and(|end| end <= info.BaseAddress as usize + info.RegionSize)
}

/// Reads engine memory after checking that it can be read.
pub fn peek<T: Plain>(at: usize) -> Option<T> {
    // SAFETY: the memory is readable (checked), and any bit pattern is a T.
    readable(at, size_of::<T>()).then(|| unsafe { (at as *const T).read_unaligned() })
}

/// Overwrites code or read-only data and puts the page protection back.
pub fn patch(at: usize, bytes: &[u8]) -> bool {
    let mut old = PAGE_PROTECTION_FLAGS::default();
    // SAFETY: callers pass a place in the game's image that they have checked; VirtualProtect fails for anything that
    // isn't mapped, and then nothing is written.
    unsafe {
        if VirtualProtect(at as *const c_void, bytes.len(), PAGE_EXECUTE_READWRITE, &mut old).is_err() {
            return false;
        }
        std::ptr::copy_nonoverlapping(bytes.as_ptr(), at as *mut u8, bytes.len());
        let _ = VirtualProtect(at as *const c_void, bytes.len(), old, &mut old);
        let _ = FlushInstructionCache(GetCurrentProcess(), Some(at as *const c_void), bytes.len());
    }
    true
}

impl Image {
    /// Reads the headers of the exe or DLL mapped at `base`; `None` when they aren't a 64-bit image with code.
    ///
    /// # Safety
    /// A module must be mapped at `base` for as long as the result is used.
    pub unsafe fn parse(base: usize) -> Option<Self> {
        // The headers are always in the first page; the size from them limits every later read.
        let mut image = Self { base, end: base + 0x1000, ..Self::NONE };
        if image.read::<u16>(base)? != 0x5A4D {
            return None;
        }
        let nt = base + image.read::<u32>(base + 0x3C)? as usize;
        if image.read::<u32>(nt)? != 0x4550 {
            return None;
        }
        image.stamp = image.read(nt + 8)?;
        let sections = image.read::<u16>(nt + 6)?;
        let optional = usize::from(image.read::<u16>(nt + 0x14)?);
        let size = image.read::<u32>(nt + 0x18 + 0x38)?;
        for i in 0..usize::from(sections) {
            let header = nt + 0x18 + optional + i * 0x28;
            let start = base + image.read::<u32>(header + 0xC)? as usize;
            let range = start..start + image.read::<u32>(header + 8)? as usize;
            match image.bytes(header, 8)? {
                b".text\0\0\0" => image.text = range,
                b".rdata\0\0" => image.rdata = range,
                b".data\0\0\0" => image.data = range,
                _ => {}
            }
        }
        if optional >= 0x70 + 4 * 8 {
            let directory = nt + 0x18 + 0x70 + 3 * 8;
            let (table, bytes): (u32, u32) = (image.read(directory)?, image.read(directory + 4)?);
            if table != 0 && table < size && bytes <= size - table {
                image.functions = base + table as usize;
                image.function_count = bytes as usize / size_of::<Function>();
            }
        }
        image.end = base + size as usize;
        while image.function_count > 0 && image.function(image.function_count - 1).is_none_or(|f| f.begin == 0) {
            image.function_count -= 1; // zero padding at the end
        }
        let inside = |r: &Range<usize>| r.start != base && r.end <= image.end && !r.is_empty();
        (inside(&image.text) && inside(&image.rdata)).then_some(image)
    }

    pub fn contains(&self, at: usize) -> bool {
        (self.base..self.end).contains(&at)
    }

    pub fn in_data(&self, at: usize) -> bool {
        if self.data.is_empty() { self.contains(at) } else { self.data.contains(&at) }
    }

    /// `len` bytes of the image, `None` when they aren't all inside it.
    pub fn bytes(&self, at: usize, len: usize) -> Option<&[u8]> {
        if at < self.base || at.checked_add(len)? > self.end {
            return None;
        }
        // SAFETY: the whole image is mapped and readable (see `parse`), and the range is inside it.
        Some(unsafe { std::slice::from_raw_parts(at as *const u8, len) })
    }

    pub fn read<T: Plain>(&self, at: usize) -> Option<T> {
        let bytes = self.bytes(at, size_of::<T>())?;
        // SAFETY: `bytes` has the size of T, and any bit pattern is a T.
        Some(unsafe { bytes.as_ptr().cast::<T>().read_unaligned() })
    }

    pub fn code(&self) -> &[u8] {
        self.bytes(self.text.start, self.text.len()).unwrap_or(&[])
    }

    /// Address relative to the base, for the log.
    pub fn rva(&self, at: usize) -> usize {
        at.wrapping_sub(self.base)
    }

    /// Target of a rip-relative operand: a 32-bit displacement at `at + operand`, next instruction at `at + next`.
    pub fn rip_target(&self, at: usize, operand: usize, next: usize) -> Option<usize> {
        Some((at + next).wrapping_add_signed(self.read::<i32>(at + operand)? as isize))
    }

    /// True when the image holds this NUL-terminated UTF-16 text at `at`.
    pub fn wide_eq(&self, at: usize, text: &str) -> bool {
        text.encode_utf16().chain([0]).enumerate().all(|(i, c)| self.read::<u16>(at.wrapping_add(i * 2)) == Some(c))
    }

    /// A live engine object: readable, its vtable in .rdata, the method at offset `method` in .text.
    pub fn is_object(&self, object: Ptr, method: usize) -> bool {
        self.method(object, method).is_some()
    }

    /// The code of an object's virtual method at offset `method`; `None` when it isn't an object of the engine.
    pub fn method(&self, object: Ptr, method: usize) -> Option<usize> {
        if object.is_null() {
            return None;
        }
        let table = peek::<usize>(object as usize).filter(|table| self.rdata.contains(table))?;
        peek::<usize>(table + method).filter(|code| self.text.contains(code))
    }

    pub fn has_functions(&self) -> bool {
        self.function_count > 0
    }

    fn function(&self, index: usize) -> Option<Function> {
        self.read(self.functions + index * size_of::<Function>())
    }

    /// The function table's entry that contains `at`. The table is sorted.
    fn find_function(&self, at: usize) -> Option<Function> {
        if !self.contains(at) {
            return None;
        }
        let rva = (at - self.base) as u32;
        let (mut low, mut high) = (0, self.function_count);
        while low < high {
            let middle = (low + high) / 2;
            let f = self.function(middle)?;
            if rva < f.begin {
                high = middle;
            } else if rva >= f.end {
                low = middle + 1;
            } else {
                return Some(f);
            }
        }
        None
    }

    /// Start of the function that contains `at`. The compiler splits some functions into chunks; a chunk's unwind data
    /// then ends with its parent's table entry (UNW_FLAG_CHAININFO), followed here up to the function's first chunk.
    pub fn function_start(&self, at: usize) -> Option<usize> {
        let mut f = self.find_function(at)?;
        for _ in 0..8 {
            let parent = if f.unwind & 1 != 0 {
                self.base + (f.unwind & !1) as usize // an entry that points at another entry
            } else {
                let info = self.base + f.unwind as usize;
                let flags = self.read::<u8>(info)? >> 3;
                if flags & 4 == 0 {
                    return Some(self.base + f.begin as usize);
                }
                let codes = usize::from(self.read::<u8>(info + 2)?);
                info + 4 + codes.next_multiple_of(2) * 2
            };
            f = self.read(parent)?;
        }
        None
    }

    /// True when the code of the function at `function` (its first chunk) holds a rip-relative reference to `target`.
    pub fn code_refers(&self, function: usize, target: usize, calls_only: bool) -> bool {
        let end = self.find_function(function).map_or(function + 0x80, |f| self.base + f.end as usize);
        let end = end.min(function + 0x1000).min(self.text.end);
        let Some(code) = end.checked_sub(function).and_then(|len| self.bytes(function, len)) else {
            return false;
        };
        code.windows(4).enumerate().any(|(i, w)| {
            let is_call = i > 0 && matches!(code[i - 1], 0xE8 | 0xE9);
            let displacement = i32::from_le_bytes([w[0], w[1], w[2], w[3]]) as isize;
            (is_call || !calls_only) && (function + i + 4).wrapping_add_signed(displacement) == target
        })
    }

    /// True when `function` sits in a virtual table (.rdata) at offset `slot`: the entries before it all point into the
    /// code.
    pub fn vtable_has(&self, function: usize, slot: usize) -> bool {
        let entry = |at| self.read::<usize>(at);
        (self.rdata.start.next_multiple_of(8)..self.rdata.end.saturating_sub(7)).step_by(8).any(|at| {
            entry(at) == Some(function)
                && at - self.rdata.start >= slot
                && (at - slot..at).step_by(8).all(|q| entry(q).is_some_and(|code| self.text.contains(&code)))
        })
    }

    fn c_text(&self, at: usize) -> Option<&str> {
        let bytes = self.bytes(at, self.end.checked_sub(at)?.min(256))?;
        CStr::from_bytes_until_nul(bytes).ok()?.to_str().ok()
    }

    /// Address of the pointer the game calls an imported function through.
    pub fn import_slot(&self, dll: &str, function: &str) -> Option<usize> {
        let nt = self.base + self.read::<u32>(self.base + 0x3C)? as usize;
        let imports = self.read::<u32>(nt + 0x18 + 0x70 + 8)?;
        if imports == 0 {
            return None;
        }
        let at = |rva: u32| self.base + rva as usize;
        for descriptor in (at(imports)..self.end).step_by(20) {
            let field = |offset| self.read::<u32>(descriptor + offset);
            let (names, name, slots) = (field(0)?, field(12)?, field(16)?);
            if name == 0 {
                return None;
            }
            if !self.c_text(at(name)).is_some_and(|n| n.eq_ignore_ascii_case(dll)) {
                continue;
            }
            let names = at(if names != 0 { names } else { slots });
            for i in 0.. {
                let entry = self.read::<usize>(names + i * 8)?;
                if entry == 0 {
                    break;
                }
                let by_ordinal = entry >> 63 != 0;
                if !by_ordinal && self.c_text(self.base + entry + 2) == Some(function) {
                    return Some(at(slots) + i * 8);
                }
            }
        }
        None
    }

    /// Points an import of the game at our function.
    pub fn replace_import(&self, dll: &str, function: &str, ours: usize) -> bool {
        self.import_slot(dll, function).is_some_and(|slot| patch(slot, &ours.to_ne_bytes()))
    }
}
