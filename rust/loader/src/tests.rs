use crate::config;
use std::sync::{Mutex, MutexGuard, Once};

/// Tests that use the loader's shared state run one at a time, in a folder of their own.
pub fn alone() -> MutexGuard<'static, ()> {
    static ALONE: Mutex<()> = Mutex::new(());
    static FOLDER: Once = Once::new();
    let guard = crate::win::lock(&ALONE);
    FOLDER.call_once(|| {
        let folder = std::env::temp_dir().join(format!("materia-loader-test-{}", std::process::id()));
        std::fs::create_dir_all(&folder).unwrap();
        config::set_folder(folder);
    });
    guard
}
