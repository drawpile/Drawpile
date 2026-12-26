// SPDX-License-Identifier: GPL-3.0-or-later
#![cfg_attr(all(windows, not(debug_assertions)), windows_subsystem = "windows")]

fn main() {
    #[cfg(windows)]
    drawpile_web::start_desktop();
    #[cfg(not(windows))]
    {
        eprintln!("The native GPUI client currently requires Windows.");
        std::process::exit(1);
    }
}
