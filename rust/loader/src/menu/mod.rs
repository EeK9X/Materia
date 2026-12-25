//! Materia's window in the ReShade overlay and Materia's own in-game menu.

/// The thread that waits for ReShade and adds the Materia window to its overlay ([Features] InGameWindow, or OwnMenu,
/// which has to know when ReShade's own window is open).
pub fn run_window() {}

/// The thread that hooks the game's swap chain for Materia's own menu ([Features] OwnMenu).
pub fn run_overlay() {}
