//! Small helpers: wide strings, shared values that are read without a lock, files.

use std::ffi::{OsString, c_void};
use std::fmt;
use std::os::windows::ffi::{OsStrExt, OsStringExt};
use std::path::{Path, PathBuf};
use std::ptr;
use std::sync::atomic::{AtomicPtr, Ordering};
use std::sync::{Mutex, MutexGuard};
use windows::Win32::Foundation::{CloseHandle, GENERIC_WRITE, HANDLE, HMODULE};
use windows::Win32::Storage::FileSystem::{
    CREATE_ALWAYS, CreateFileW, DeleteFileW, FILE_ATTRIBUTE_DIRECTORY, FILE_ATTRIBUTE_NORMAL,
    FILE_CREATION_DISPOSITION, FILE_SHARE_MODE, GetFileAttributesW, INVALID_FILE_ATTRIBUTES, WriteFile,
};
use windows::Win32::System::LibraryLoader::GetModuleFileNameW;
use windows::Win32::System::SystemInformation::GetSystemDirectoryW;
use windows::core::PCWSTR;

/// A text as NUL-terminated UTF-16, ready for Windows and the engine.
pub fn wide(text: &str) -> Vec<u16> {
    text.encode_utf16().chain([0]).collect()
}

pub fn wide_path(path: &Path) -> Vec<u16> {
    path.as_os_str().encode_wide().chain([0]).collect()
}

/// The characters of a NUL-terminated buffer before its NUL.
pub fn until_nul(buffer: &[u16]) -> &[u16] {
    &buffer[..buffer.iter().position(|&c| c == 0).unwrap_or(buffer.len())]
}

/// Shows UTF-16 text in a log line without allocating.
pub struct W<'a>(pub &'a [u16]);

impl fmt::Display for W<'_> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        use fmt::Write;
        char::decode_utf16(until_nul(self.0).iter().copied())
            .try_for_each(|c| f.write_char(c.unwrap_or(char::REPLACEMENT_CHARACTER)))
    }
}

/// A NUL-terminated UTF-16 text in memory we don't own.
///
/// # Safety
/// `text` must be null or point to a NUL-terminated UTF-16 text that stays valid while the result is used.
pub unsafe fn wide_at<'a>(text: *const u16) -> &'a [u16] {
    if text.is_null() {
        return &[];
    }
    // SAFETY: the caller promises a NUL-terminated text.
    unsafe { std::slice::from_raw_parts(text, PCWSTR(text).len()) }
}

/// A value that is replaced as a whole and read from any thread without a lock. Old values are never freed: a hook may
/// still be reading them. The loader sets each one once per start.
pub struct Published<T: 'static>(AtomicPtr<T>);

impl<T: Send + Sync> Published<T> {
    pub const fn new(first: &'static T) -> Self {
        Self(AtomicPtr::new(ptr::from_ref(first).cast_mut()))
    }

    pub fn get(&self) -> &'static T {
        // SAFETY: the pointer always comes from a 'static reference (`new`) or a leaked box (`set`).
        unsafe { &*self.0.load(Ordering::Acquire) }
    }

    pub fn set(&self, value: T) {
        self.0.store(Box::leak(Box::new(value)), Ordering::Release);
    }
}

/// Locks, also after a panic in another thread that held it.
pub fn lock<T>(mutex: &Mutex<T>) -> MutexGuard<'_, T> {
    mutex.lock().unwrap_or_else(|poisoned| poisoned.into_inner())
}

/// Attributes of the file at a NUL-terminated path, `None` when there is none.
fn attributes(path: PCWSTR) -> Option<u32> {
    // SAFETY: a NUL-terminated path; the call only reads it.
    let found = unsafe { GetFileAttributesW(path) };
    (found != INVALID_FILE_ATTRIBUTES).then_some(found)
}

/// True for a file (not a folder) at a NUL-terminated path.
pub fn file_exists_at(path: PCWSTR) -> bool {
    attributes(path).is_some_and(|a| a & FILE_ATTRIBUTE_DIRECTORY.0 == 0)
}

pub fn file_exists(path: &Path) -> bool {
    file_exists_at(PCWSTR(wide_path(path).as_ptr()))
}

pub fn folder_exists(path: &Path) -> bool {
    attributes(PCWSTR(wide_path(path).as_ptr())).is_some_and(|a| a & FILE_ATTRIBUTE_DIRECTORY.0 != 0)
}

/// Reads a whole file of 1 byte to 4 MB; `None` when it is missing, empty or larger.
pub fn read_file(path: &Path) -> Option<Vec<u8>> {
    let size = std::fs::metadata(path).ok()?.len();
    if size == 0 || size > 4 << 20 {
        return None;
    }
    std::fs::read(path).ok()
}

/// Opens a file for writing, writes `data` and closes it. Allocates nothing, so it works while the process is ending.
pub fn write_raw(
    path: &[u16],
    access: u32,
    share: FILE_SHARE_MODE,
    how: FILE_CREATION_DISPOSITION,
    data: &[u8],
) -> bool {
    if path.first().is_none_or(|&c| c == 0) || path.last() != Some(&0) {
        return false;
    }
    // SAFETY: `path` ends with a NUL (checked above); the handle is used and closed here only.
    unsafe {
        let Ok(file) = CreateFileW(PCWSTR(path.as_ptr()), access, share, None, how, FILE_ATTRIBUTE_NORMAL, None) else {
            return false;
        };
        let mut written = 0;
        let ok = data.is_empty() || WriteFile(file, Some(data), Some(&mut written), None).is_ok();
        let _ = CloseHandle(file);
        ok && written as usize == data.len()
    }
}

/// Replaces a file's contents without allocating (see `write_raw`).
pub fn overwrite(path: &[u16], data: &[u8]) -> bool {
    write_raw(path, GENERIC_WRITE.0, windows::Win32::Storage::FileSystem::FILE_SHARE_READ, CREATE_ALWAYS, data)
}

pub fn close(handle: HANDLE) {
    // SAFETY: callers pass a handle they own and don't use afterwards.
    let _ = unsafe { CloseHandle(handle) };
}

pub type Ptr = *mut c_void;

/// Text in a buffer on the stack, cut at a character boundary when it gets too long.
pub struct LineBuffer<const N: usize> {
    text: [u8; N],
    len: usize,
}

impl<const N: usize> LineBuffer<N> {
    pub fn new() -> Self {
        Self { text: [0; N], len: 0 }
    }
    pub fn bytes(&self) -> &[u8] {
        &self.text[..self.len]
    }
    /// Ends the line; there is always room for that.
    pub fn end(&mut self) {
        self.text[self.len..self.len + 2].copy_from_slice(b"\r\n");
        self.len += 2;
    }
}

impl<const N: usize> fmt::Write for LineBuffer<N> {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        let room = (N - 2).saturating_sub(self.len);
        let cut = &s[..s.floor_char_boundary(room)];
        self.text[self.len..self.len + cut.len()].copy_from_slice(cut.as_bytes());
        self.len += cut.len();
        if cut.len() < s.len() { Err(fmt::Error) } else { Ok(()) }
    }
}

/// Deletes the file at a NUL-terminated path; a missing one is fine.
pub fn delete_file(path: &[u16]) {
    if path.len() > 1 && path.last() == Some(&0) {
        // SAFETY: the path ends with a NUL.
        let _ = unsafe { DeleteFileW(PCWSTR(path.as_ptr())) };
    }
}

/// The full path of a loaded DLL or, for a null handle, of the program.
pub fn module_path(module: HMODULE) -> Option<PathBuf> {
    let mut buffer = vec![0; 1 << 15];
    // SAFETY: the buffer's size goes along with it.
    let length = unsafe { GetModuleFileNameW(Some(module), &mut buffer) } as usize;
    (length > 0 && length < buffer.len()).then(|| OsString::from_wide(&buffer[..length]).into())
}

pub fn system_folder() -> Option<PathBuf> {
    let mut buffer = [0; 1024];
    // SAFETY: the buffer's size goes along with it.
    let length = unsafe { GetSystemDirectoryW(Some(&mut buffer)) } as usize;
    (length > 0 && length < buffer.len()).then(|| OsString::from_wide(&buffer[..length]).into())
}

/// Shows a number like C's %g: 6 significant digits, no trailing zeros.
pub struct G(pub f64);

impl fmt::Display for G {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        if self.0 == 0.0 || !self.0.is_finite() {
            return write!(f, "{}", if self.0 == 0.0 { 0.0 } else { self.0 });
        }
        // Rounded to 6 digits first: 999999.5 has to count as 1e+06.
        let rounded = format!("{:.5e}", self.0);
        let (digits, exponent) = rounded.split_once('e').unwrap_or((&rounded, "0"));
        let exponent: i32 = exponent.parse().unwrap_or(0);
        if (-4..6).contains(&exponent) {
            let fixed = format!("{:.*}", (5 - exponent) as usize, self.0);
            let short = if fixed.contains('.') { fixed.trim_end_matches('0').trim_end_matches('.') } else { &fixed };
            return f.write_str(short);
        }
        let digits = digits.trim_end_matches('0').trim_end_matches('.');
        write!(f, "{digits}e{}{:02}", if exponent < 0 { '-' } else { '+' }, exponent.abs())
    }
}

pub fn sleep(milliseconds: u32) {
    // SAFETY: no pointers.
    unsafe { windows::Win32::System::Threading::Sleep(milliseconds) };
}
