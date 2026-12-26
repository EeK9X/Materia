//! Nothing of ours may take the game down: every function the game or Windows calls runs its own work in `shielded`. A
//! panic there is logged, that part of the loader stays off for the rest of the session, and the game goes on.
//!
//! Call the game's original function outside `shielded`: an exception of the game must pass through untouched, so hooks
//! are `extern "C-unwind"`.

use crate::win::close;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::sync::atomic::{AtomicU32, Ordering};
use windows::Win32::System::Threading::{CreateThread, THREAD_CREATION_FLAGS};

/// The parts that are switched off one by one.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u32)]
pub enum Part {
    Start,
    Console,
    LooseFiles,
    Resolution,
    Fov,
    CVars,
    ExitGuard,
    PatchGuard,
    Window,
    Menu,
}

static OFF: AtomicU32 = AtomicU32::new(0);

pub fn is_off(part: Part) -> bool {
    OFF.load(Ordering::Relaxed) & (1 << part as u32) != 0
}

/// Switches a part off for the rest of the session: it can't work here.
pub fn switch_off(part: Part) {
    OFF.fetch_or(1 << part as u32, Ordering::Relaxed);
}

#[cfg(test)]
pub fn switch_on(part: Part) {
    OFF.fetch_and(!(1 << part as u32), Ordering::Relaxed);
}

/// Runs a part's own work; `None` when it panicked now or before.
pub fn shielded<R>(part: Part, work: impl FnOnce() -> R) -> Option<R> {
    if is_off(part) {
        return None;
    }
    match catch_unwind(AssertUnwindSafe(work)) {
        Ok(result) => Some(result),
        Err(payload) => {
            switch_off(part);
            std::mem::forget(payload); // dropping it could panic again
            crate::logln!("internal: {part:?} stopped after an error; the game goes on without it");
            None
        }
    }
}

/// Starts a thread for a part of the loader. Allowed in DllMain: the thread begins once DllMain is done.
pub fn spawn(part: Part, work: fn()) -> bool {
    struct Job(Part, fn());
    unsafe extern "system" fn run(job: *mut std::ffi::c_void) -> u32 {
        // SAFETY: `job` is the box `spawn` made for this thread.
        let Job(part, work) = *unsafe { Box::from_raw(job.cast::<Job>()) };
        shielded(part, work);
        0
    }
    let job = Box::into_raw(Box::new(Job(part, work)));
    // SAFETY: `run` takes over the box; when no thread starts it is freed here.
    unsafe {
        match CreateThread(None, 0, Some(run), Some(job.cast()), THREAD_CREATION_FLAGS(0), None) {
            Ok(thread) => {
                close(thread);
                true
            }
            Err(_) => {
                drop(Box::from_raw(job));
                false
            }
        }
    }
}

/// Logs where a panic happened instead of printing it to a console the game doesn't have.
pub fn log_panics() {
    std::panic::set_hook(Box::new(|info| {
        let at = info.location();
        crate::logln!("internal: error at {}:{}", at.map_or("?", |l| l.file()), at.map_or(0, |l| l.line()));
    }));
}
