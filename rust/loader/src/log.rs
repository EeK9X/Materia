//! The log file next to the DLL (ff7r_loader.log). Plain Windows file calls and a buffer on the stack: safe in DllMain,
//! from any thread, and from the hooks (no allocation).

use crate::win::{LineBuffer, Published, lock, write_raw};
use std::fmt::{self, Write};
use std::sync::Mutex;
use windows::Win32::Storage::FileSystem::{FILE_APPEND_DATA, FILE_SHARE_READ, FILE_SHARE_WRITE, OPEN_ALWAYS};
use windows::Win32::System::SystemInformation::GetLocalTime;

static NO_PATH: Vec<u16> = Vec::new();
/// NUL-terminated path of the log; empty: no log.
static PATH: Published<Vec<u16>> = Published::new(&NO_PATH);
static WRITING: Mutex<()> = Mutex::new(());

pub fn set_path(path: Vec<u16>) {
    PATH.set(path);
}

fn append(data: &[u8]) -> bool {
    write_raw(PATH.get(), FILE_APPEND_DATA.0, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_ALWAYS, data)
}

/// True when the log file can be written (it is created when missing).
pub fn writable() -> bool {
    append(&[])
}

type Line = LineBuffer<1024>;

fn format(args: fmt::Arguments<'_>) -> Line {
    // SAFETY: the call only fills in and returns the time.
    let t = unsafe { GetLocalTime() };
    let mut line = Line::new();
    let _ = write!(line, "[{:02}:{:02}:{:02}] ", t.wHour, t.wMinute, t.wSecond);
    let _ = line.write_fmt(args);
    line.end();
    line
}

pub fn write(args: fmt::Arguments<'_>) {
    if PATH.get().is_empty() {
        return;
    }
    let line = format(args);
    let _writing = lock(&WRITING);
    append(line.bytes());
}

/// Writes without waiting for another thread: one may hold the lock while the process hangs.
pub fn write_unlocked(args: fmt::Arguments<'_>) {
    let line = format(args);
    append(line.bytes());
}

/// Writes one line to the loader's log, with the time in front.
#[macro_export]
macro_rules! logln {
    ($($arg:tt)*) => { $crate::log::write(format_args!($($arg)*)) };
}
