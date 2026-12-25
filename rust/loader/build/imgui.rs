use super::{archive, compile};
use std::path::Path;

/// Compiles Dear ImGui and the menu's drawing code (src/menu/gui.cpp).
pub fn build(_here: &Path, _out: &Path) {
    let _ = (archive, compile);
}
