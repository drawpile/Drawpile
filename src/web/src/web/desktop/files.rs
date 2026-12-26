// SPDX-License-Identifier: GPL-3.0-or-later
use super::Replica;
use std::{
    ffi::OsString,
    fs::File,
    io::{self, Read, Write},
    path::{Path, PathBuf},
};

pub(super) enum Launch {
    Blank,
    Open(PathBuf),
    Room(String),
    Smoke,
    Invalid,
}

impl Launch {
    pub(super) fn parse(mut args: impl Iterator<Item = OsString>) -> Self {
        let Some(arg) = args.next() else {
            return Self::Blank;
        };
        let mode = match arg.to_str() {
            Some("--blank") => Self::Blank,
            Some("--smoke-test") => Self::Smoke,
            Some("--open" | "--") => match args.next() {
                Some(path) if !path.is_empty() => Self::Open(path.into()),
                _ => Self::Invalid,
            },
            Some(s) if s.starts_with("--room=") => Self::Room(s["--room=".len()..].into()),
            Some(s) if s.starts_with("--open=") && s.len() > 7 => Self::Open(s[7..].into()),
            Some(s) if s.starts_with('-') || s.is_empty() => Self::Invalid,
            _ => Self::Open(arg.into()),
        };
        if args.next().is_some() {
            Self::Invalid
        } else {
            mode
        }
    }
}

pub(super) fn load(path: &Path) -> Option<Replica> {
    const MAX: u64 = 64 * 1024 * 1024;
    let file = File::open(path).ok()?;
    let info = file.metadata().ok()?;
    if !info.is_file() || info.len() > MAX {
        return None;
    }
    let mut data = Vec::with_capacity(info.len() as usize);
    file.take(MAX + 1).read_to_end(&mut data).ok()?;
    if data.len() > MAX as usize {
        return None;
    }
    Replica::from_file(&data)
}

// Keep the previous drawing intact if encoding, writing or flushing fails.
// Creating the temporary file alongside the destination avoids cross-volume moves.
pub(super) fn save(path: &Path, write: impl FnOnce(&mut File) -> io::Result<()>) -> io::Result<()> {
    let parent = path
        .parent()
        .filter(|p| !p.as_os_str().is_empty())
        .unwrap_or(Path::new("."));
    let mut temp = tempfile::NamedTempFile::new_in(parent)?;
    write(temp.as_file_mut())?;
    temp.as_file_mut().flush()?;
    temp.as_file().sync_all()?;
    temp.persist(path).map_err(|e| e.error)?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn startup_accepts_a_single_native_path_or_room() {
        let path = r"C:\作品\first sketch.dpr";
        for args in [vec![path], vec!["--open", path], vec!["--", path]] {
            assert!(
                matches!(Launch::parse(args.into_iter().map(OsString::from)),Launch::Open(p) if p==Path::new(path))
            );
        }
        assert!(
            matches!(Launch::parse([OsString::from("--open=hello.png")].into_iter()),Launch::Open(p) if p==Path::new("hello.png"))
        );
        for args in [
            vec!["--open"],
            vec!["--open="],
            vec!["--room=room", path],
            vec![path, path],
        ] {
            assert!(matches!(
                Launch::parse(args.into_iter().map(OsString::from)),
                Launch::Invalid
            ));
        }
    }

    #[test]
    fn incomplete_save_never_replaces_the_existing_project() {
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().join("絵 01.dpr");
        let original = Replica::default().project().unwrap();
        save(&path, |f| f.write_all(&original)).unwrap();
        let result = save(&path, |f| {
            f.write_all(b"incomplete")?;
            Err(io::Error::other("simulated write interruption"))
        });
        assert!(result.is_err());
        assert_eq!(load(&path).unwrap().project().unwrap(), original);
        assert_eq!(std::fs::read_dir(dir.path()).unwrap().count(), 1);
        let mut updated = Replica::default();
        updated.enqueue(
            crate::session::Command::AddLayer(13),
            &mut Default::default(),
        );
        save(&path, |f| f.write_all(&updated.project().unwrap())).unwrap();
        assert!(load(&path).unwrap().drawing.layer(13).is_some());
    }
}
