use super::{archive, compile};
use std::path::Path;

/// Compiles Dear ImGui and the menu's drawing code (src/menu/*.cpp). No exceptions, no RTTI, nothing of libstdc++: the
/// DLL needs no DLL of the compiler's.
pub fn build(here: &Path, out: &Path) {
    let menu = here.join("src/menu");
    let reshade = here.join("../../src/reshade");
    let imgui = here.join("../../third_party/imgui");
    let backends = imgui.join("backends");
    let mut common: Vec<String> = [
        "-Os",
        "-DNDEBUG",
        "-fno-exceptions",
        "-fno-rtti",
        "-fno-threadsafe-statics",
        "-ffunction-sections",
        "-fdata-sections",
        // MinGW's d3d12.h then calls methods that return a struct the way Windows' d3d12.dll returns it.
        "-DWIDL_EXPLICIT_AGGREGATE_RETURNS",
        "-DIMGUI_IMPL_WIN32_DISABLE_GAMEPAD",
        "-DIMGUI_DISABLE_DEMO_WINDOWS",
        "-DIMGUI_DISABLE_DEBUG_TOOLS",
        "-DIMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS",
    ]
    .map(String::from)
    .to_vec();
    common.extend([&reshade, &imgui, &backends].map(|folder| format!("-I{}", folder.display())));

    // Materia's own Dear ImGui gets a namespace of its own, so it never meets ReShade's.
    const OWN: &str = "-DImGui=MGui";
    const COMPILER: &str = "-DD3DCompile=Materia_D3DCompile";
    let warnings = ["-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-missing-field-initializers"];
    let sources = [
        (imgui.join("imgui.cpp"), vec![OWN, "-w"]),
        (imgui.join("imgui_draw.cpp"), vec![OWN, "-w"]),
        (imgui.join("imgui_tables.cpp"), vec![OWN, "-w"]),
        (imgui.join("imgui_widgets.cpp"), vec![OWN, "-w"]),
        (backends.join("imgui_impl_win32.cpp"), vec![OWN, "-w"]),
        (backends.join("imgui_impl_dx11.cpp"), vec![OWN, "-w", COMPILER]),
        (
            backends.join("imgui_impl_dx12.cpp"),
            vec![OWN, "-w", COMPILER, "-DCreateDXGIFactory1=Materia_CreateDXGIFactory1"],
        ),
        (menu.join("gui.cpp"), [&[OWN], &warnings[..]].concat()),
        (menu.join("reshade.cpp"), warnings.to_vec()),
        // Only the tests use this object; the linker takes it from the archive only for them.
        (menu.join("test_host.cpp"), [&[OWN], &warnings[..]].concat()),
    ];
    let objects: Vec<_> = std::thread::scope(|scope| {
        let jobs: Vec<_> = sources
            .iter()
            .map(|(source, flags)| {
                let flags: Vec<String> = common.iter().cloned().chain(flags.iter().map(|f| f.to_string())).collect();
                scope.spawn(move || compile("x86_64-w64-mingw32-g++", source, out, &flags))
            })
            .collect();
        jobs.into_iter().map(|job| job.join().unwrap()).collect()
    });
    archive("materia_menu", &objects, out);
    // Interface ids; user32 and gdi32 are needed by Dear ImGui's Win32 backend.
    println!("cargo:rustc-link-lib=dylib=user32");
    println!("cargo:rustc-link-lib=dylib=gdi32");
    println!("cargo:rustc-link-lib=static:-bundle=dxguid");
    for watched in [&reshade, &imgui, &menu.join("rows.h")] {
        println!("cargo:rerun-if-changed={}", watched.display());
    }
    for (source, _) in &sources {
        println!("cargo:rerun-if-changed={}", source.display());
    }
    println!("cargo:rerun-if-changed=build/imgui.rs");
}
