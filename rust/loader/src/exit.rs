//! Exit guard: ends a quit that stalls after the game's window closed.

use crate::config::config;
use crate::win::{sleep, until_nul};
use crate::{guard, logln};
use windows::Win32::Foundation::{HWND, LPARAM};
use windows::Win32::System::Threading::{GetCurrentProcess, GetCurrentProcessId, TerminateProcess};
use windows::Win32::UI::WindowsAndMessaging::{
    EnumWindows, GW_OWNER, GetClassNameW, GetWindow, GetWindowThreadProcessId, IsWindow, IsWindowVisible,
};
use windows::core::BOOL;

/// The game's window (class UnrealWindow, not its splash or a helper window).
pub fn main_window() -> Option<HWND> {
    unsafe extern "system" fn check(window: HWND, found: LPARAM) -> BOOL {
        let mut class = [0; 32];
        let mut process = 0;
        // SAFETY: plain queries; the class name's buffer goes along with its size.
        let ours = unsafe {
            GetWindowThreadProcessId(window, Some(&mut process));
            process == GetCurrentProcessId()
                && IsWindowVisible(window).as_bool()
                && GetWindow(window, GW_OWNER).is_err()
                && GetClassNameW(window, &mut class) > 0
                && until_nul(&class).iter().copied().eq("UnrealWindow".encode_utf16())
        };
        if ours {
            // SAFETY: `found` is the variable of the call below, which is waiting for EnumWindows.
            unsafe { *(found.0 as *mut Option<HWND>) = Some(window) };
        }
        (!ours).into()
    }
    let mut found: Option<HWND> = None;
    // SAFETY: `check` runs only during the call and writes to `found`. It fails when `check` stops it: that is fine.
    let _ = unsafe { EnumWindows(Some(check), LPARAM(&raw mut found as isize)) };
    found
}

/// Watches the game's window for as long as the game runs.
pub fn watch() {
    let mut tries = 0;
    let mut window = loop {
        if let Some(window) = main_window() {
            break window;
        }
        tries += 1;
        sleep(if tries <= 240 { 250 } else { 1000 });
    };
    logln!("exit-guard: watching the game window");
    let seconds = config().exit_guard_seconds;
    loop {
        // SAFETY: any handle value is fine.
        if unsafe { IsWindow(Some(window)) }.as_bool() {
            sleep(750);
            continue;
        }
        let another = (0..seconds * 2).find_map(|_| {
            sleep(500);
            main_window()
        });
        if let Some(another) = another {
            window = another;
            continue;
        }
        crate::log::write_unlocked(format_args!(
            "exit-guard: game window closed and the process did not exit within {seconds} s; forcing termination"
        ));
        guard::clean_exit(); // the window closed first: a quit, not a crash
        // SAFETY: our own process.
        let _ = unsafe { TerminateProcess(GetCurrentProcess(), 0) };
    }
}
