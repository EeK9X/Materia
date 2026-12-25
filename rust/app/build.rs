include!("../appkit/build/resources.rs");

fn main() {
    let version = std::env::var("CARGO_PKG_VERSION").unwrap();
    add_resources(
        "Materia-Rust",
        "Materia (Rust preview): settings, HDR and DLSS for FF7 Remake",
        &version,
        "../../src/configurator/ff7r_configurator.ico",
        "bins",
    );
}
