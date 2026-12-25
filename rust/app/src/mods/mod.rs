//! The mods: what each one is, what a download holds, and which files are in the game.
//!
//! Each mod has its own folder under Mods. The user downloads it from its page; Install... unpacks it there. Only files
//! Materia recognizes go into the game, each checked against audited builds or NVIDIA's signature. The game folder is
//! always worked out anew from the list of installed files, the mods that are on and the graphics mode ("sync"), so
//! every step can be undone.

pub mod defs;
pub mod downloads;
pub mod hash;
pub mod list;
pub mod scan;
pub mod sync;
