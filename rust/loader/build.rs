use std::path::{Path, PathBuf};
use std::process::Command;

mod imgui {
    include!("build/imgui.rs");
}

fn main() {
    let here = PathBuf::from(std::env::var_os("CARGO_MANIFEST_DIR").unwrap());
    let out = PathBuf::from(std::env::var_os("OUT_DIR").unwrap());
    let src = here.join("../../src");

    // MinHook (BSD 2-clause): the C sources in the repo, compiled with the installed MinGW compiler.
    let minhook = src.join("minhook");
    let mut objects = Vec::new();
    for name in ["buffer.c", "hook.c", "trampoline.c", "hde/hde64.c"] {
        objects.push(compile("x86_64-w64-mingw32-gcc", &minhook.join(name), &out, &["-O2".into()]));
    }
    archive("minhook", &objects, &out);
    println!("cargo:rerun-if-changed={}", minhook.display());

    imgui::build(&here, &out);

    println!("cargo:rustc-cdylib-link-arg={}", here.join("exports.def").display());
    println!("cargo:rerun-if-changed=exports.def");
    println!("cargo:rerun-if-changed=build.rs");
}

/// Compiles one source file to an object in `out` and returns its path.
fn compile(compiler: &str, source: &Path, out: &Path, flags: &[String]) -> PathBuf {
    let object = out.join(format!("{}.o", source.file_stem().unwrap().to_string_lossy()));
    let mut command = Command::new(compiler);
    // Keeps the folder this is built in out of the DLL.
    command.arg(format!("-ffile-prefix-map={}=.", source.parent().unwrap().display()));
    run(command.args(flags).arg("-c").arg(source).arg("-o").arg(&object));
    object
}

/// Packs objects into a static library and links it.
fn archive(name: &str, objects: &[PathBuf], out: &Path) {
    let library = out.join(format!("lib{name}.a"));
    let _ = std::fs::remove_file(&library);
    run(Command::new("x86_64-w64-mingw32-ar").arg("crs").arg(&library).args(objects));
    println!("cargo:rustc-link-search=native={}", out.display());
    println!("cargo:rustc-link-lib=static={name}");
}

fn run(command: &mut Command) {
    let status = command.status().unwrap_or_else(|e| panic!("could not start {command:?}: {e}"));
    assert!(status.success(), "{command:?} failed");
}
