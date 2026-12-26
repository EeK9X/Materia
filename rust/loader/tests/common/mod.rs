//! The finished DLL, in folders and programs of its own. LOADER_TEST_DLL names the DLL file to test; without it, the one
//! of this build. Under Wine, WINEDLLOVERRIDES="version,xinput1_3=n,b" makes it take these files rather than its own.

use std::os::windows::ffi::OsStrExt;
use std::path::{Path, PathBuf};
use std::process::Command;
use windows::Win32::Foundation::HMODULE;
use windows::Win32::System::LibraryLoader::LoadLibraryW;
use windows::core::PCWSTR;

pub fn wide(path: &Path) -> Vec<u16> {
    path.as_os_str().encode_wide().chain([0]).collect()
}

pub fn dll() -> PathBuf {
    if let Some(path) = std::env::var_os("LOADER_TEST_DLL") {
        return path.into();
    }
    let program = std::env::current_exe().unwrap();
    let mut places = program.ancestors().map(|folder| folder.join("materia_loader.dll"));
    places.find(|p| p.exists()).expect("build the DLL first, or name it in LOADER_TEST_DLL")
}

/// A new folder with our DLL in it, deleted at the end.
pub struct Folder(pub PathBuf);

impl Folder {
    pub fn new(name: &str) -> Self {
        let folder = std::env::temp_dir().join(format!("materia-loader-{name}-{}", std::process::id()));
        std::fs::create_dir_all(&folder).unwrap();
        Self(folder)
    }
    pub fn add_dll(&self, name: &str) -> PathBuf {
        let path = self.0.join(name);
        std::fs::copy(dll(), &path).unwrap();
        path
    }
    pub fn text(&self, name: &str) -> String {
        std::fs::read_to_string(self.0.join(name)).unwrap_or_default()
    }
}

impl Drop for Folder {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

pub fn load(path: &Path) -> HMODULE {
    // SAFETY: a NUL-terminated path of our own DLL or the system's.
    unsafe { LoadLibraryW(PCWSTR(wide(path).as_ptr())) }.unwrap()
}

/// Runs the test `name` in a copy of this program as ff7remake_.exe in `folder`, with a plan of what to do there.
pub fn play(folder: &Folder, name: &str, plan: &str) -> bool {
    let game = folder.0.join("ff7remake_.exe");
    if !game.exists() {
        std::fs::copy(std::env::current_exe().unwrap(), &game).unwrap();
    }
    let mut run = Command::new(&game);
    run.args([name, "--exact", "--nocapture"]).env("LOADER_TEST_PLAN", plan);
    run.env("LOCALAPPDATA", folder.0.join("Local"));
    run.output().unwrap().status.success()
}
