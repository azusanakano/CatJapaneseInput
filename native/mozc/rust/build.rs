//! Compile the pinned utf8proc for both Cargo tests and the server library.
//! The build is offline. On Windows use the same x64 developer shell as Mozc.
use std::{env, path::PathBuf, process::Command};

fn run(cmd: &mut Command) {
    let status = cmd.status().unwrap_or_else(|e| panic!("{cmd:?}: {e}"));
    assert!(status.success(), "{cmd:?} failed: {status}");
}

fn main() {
    let out = PathBuf::from(env::var_os("OUT_DIR").unwrap());
    println!("cargo:rerun-if-changed=unicode_tables.c");
    println!("cargo:rerun-if-changed=../third_party/utf8proc");
    if env::var("CARGO_CFG_TARGET_ENV").as_deref() == Ok("msvc") {
        println!("cargo:rerun-if-changed=unicode_tables.cmd");
        run(Command::new("cmd.exe")
            .args(["/d", "/c", "unicode_tables.cmd"])
            .env("OUT_DIR", &out));
    } else {
        let obj = out.join("unicode_tables.o");
        println!("cargo:rerun-if-env-changed=CC");
        println!("cargo:rerun-if-env-changed=AR");
        run(
            Command::new(env::var_os("CC").unwrap_or_else(|| "cc".into()))
                .args(["-std=c11", "-O2", "-fPIC", "-c", "unicode_tables.c", "-o"])
                .arg(&obj),
        );
        run(
            Command::new(env::var_os("AR").unwrap_or_else(|| "ar".into()))
                .arg("crs")
                .arg(out.join("libcatj_unicode.a"))
                .arg(obj),
        );
    }
    println!("cargo:rustc-link-search=native={}", out.display());
    println!("cargo:rustc-link-lib=static=catj_unicode");
}
