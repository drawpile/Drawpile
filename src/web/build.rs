// SPDX-License-Identifier: GPL-3.0-or-later
use std::env;

fn main() {
    println!("cargo:rerun-if-changed=drawpile.manifest");
    if env::var_os("CARGO_FEATURE_DESKTOP").is_some()
        && env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("windows")
        && env::var("CARGO_CFG_TARGET_ENV").as_deref() == Ok("msvc")
    {
        // MSVC can embed this directly, without building a C++ SDK locator.
        let root = env::var("CARGO_MANIFEST_DIR").unwrap();
        println!("cargo:rustc-link-arg-bin=drawpile=/MANIFEST:EMBED");
        println!("cargo:rustc-link-arg-bin=drawpile=/MANIFESTINPUT:{root}/drawpile.manifest");
    }
}
