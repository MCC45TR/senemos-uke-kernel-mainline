// SPDX-License-Identifier: GPL-2.0-only
//! Host-only inspection of newc archives. No extraction or target execution.
use std::io::{self, Read};
use std::os::unix::ffi::OsStrExt;
use std::path::Path;

fn number(bytes: &[u8]) -> io::Result<usize> {
    let invalid = || io::Error::other("invalid newc field");
    let value = std::str::from_utf8(bytes).map_err(|_| invalid())?;
    usize::from_str_radix(value, 16).map_err(|_| invalid())
}

fn check(name: &[u8], head: &[u8]) -> io::Result<()> {
    let python = head.starts_with(b"#!")
        && head
            .split(|&b| b == b'\n')
            .next()
            .unwrap_or_default()
            .split(|b| b.is_ascii_whitespace() || *b == b'/')
            .any(|p| p.starts_with(b"python") || p.starts_with(b"pypy"));
    if head.starts_with(b"\x7fELF") {
        // Android first-stage payloads can also contain 32-bit ARM objects.
        if head.len() < 20
            || head[5] != 1
            || !matches!((head[4], head[18], head[19]), (2, 183, 0) | (1, 40, 0))
        {
            return Err(io::Error::other(format!(
                "foreign ELF in {}",
                String::from_utf8_lossy(name)
            )));
        }
    }
    if python {
        return Err(io::Error::other(format!(
            "Python entry point in {}",
            String::from_utf8_lossy(name)
        )));
    }
    Ok(())
}

fn skip(input: &mut impl Read, bytes: usize) -> io::Result<()> {
    if io::copy(&mut input.take(bytes as u64), &mut io::sink())? != bytes as u64 {
        return Err(io::Error::other("truncated newc data"));
    }
    Ok(())
}

fn check_member(path: &[u8]) -> io::Result<()> {
    let name = path.rsplit(|&c| c == b'/').next().unwrap_or_default();
    let lower = name.to_ascii_lowercase();
    if [b".py".as_slice(), b".pyc", b".pyo", b".pyz"]
        .iter()
        .any(|ext| lower.ends_with(ext))
        || lower.starts_with(b"libpython")
        || lower.starts_with(b"pypy")
        || lower
            .strip_prefix(b"python")
            .is_some_and(|v| v.iter().all(|b| b.is_ascii_digit() || *b == b'.'))
    {
        return Err(io::Error::other(format!(
            "Python boot archive member {}",
            String::from_utf8_lossy(path)
        )));
    }
    Ok(())
}
fn archive(input: &mut impl Read) -> io::Result<()> {
    let mut remaining: usize = 512 * 1024 * 1024;
    for _ in 0..100_000 {
        let mut header = [0; 110];
        input.read_exact(&mut header)?;
        if &header[..6] != b"070701" {
            return Err(io::Error::other("expected newc"));
        }
        let size = number(&header[54..62])?;
        let n = number(&header[94..102])?;
        if !(2..=4096).contains(&n) || size > remaining {
            return Err(io::Error::other("invalid newc lengths"));
        }
        remaining -= size;
        let mut path = vec![0; n];
        input.read_exact(&mut path)?;
        if path.pop() != Some(0) || path.contains(&0) {
            return Err(io::Error::other("bad newc path"));
        }
        skip(input, (110 + n).next_multiple_of(4) - 110 - n)?;
        if path == b"TRAILER!!!" {
            let mut padding = Vec::new();
            input.take(4097).read_to_end(&mut padding)?;
            if size != 0 || padding.len() > 4096 || padding.iter().any(|&v| v != 0) {
                return Err(io::Error::other("unexpected data after newc trailer"));
            }
            return Ok(());
        }
        check_member(&path)?;
        let mut head = [0; 256];
        let head = &mut head[..size.min(256)];
        input.read_exact(head)?;
        check(&path, head)?;
        skip(input, size.next_multiple_of(4) - head.len())?;
    }
    Err(io::Error::other("missing newc trailer"))
}

fn tree(dir: &Path) -> io::Result<()> {
    for entry in dir.read_dir()? {
        let entry = entry?;
        let kind = entry.file_type()?;
        if kind.is_dir() {
            tree(&entry.path())?;
        } else if kind.is_file() {
            let mut data = Vec::new();
            std::fs::File::open(entry.path())?
                .take(256)
                .read_to_end(&mut data)?;
            check(entry.path().as_os_str().as_bytes(), &data)?;
        }
    }
    Ok(())
}

fn main() -> io::Result<()> {
    if let Some(path) = std::env::args_os().nth(1) {
        tree(Path::new(&path))
    } else {
        archive(&mut io::stdin().lock())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn checks_boot_members_even_without_shebangs() {
        for path in [
            b"a.py".as_slice(),
            b"d/a.pyc",
            b"bin/python3.15",
            b"lib/libpython.so",
            b"pypy",
        ] {
            assert!(check_member(path).is_err());
        }
        check_member(b"bin/sh").unwrap();
    }

    #[test]
    fn rejects_wrong_target_and_interpreter() {
        let mut elf = [0; 20];
        elf[..6].copy_from_slice(b"\x7fELF\x02\x01");
        elf[18] = 183;
        check(b"arm64", &elf).unwrap();
        elf[18] = 62;
        assert!(check(b"x86_64", &elf).is_err());
        assert!(check(b"tool", b"#!/usr/bin/env python3\n").is_err());
        assert!(check(b"tool", b"#!/usr/bin/pypy3\n").is_err());
        assert!(check(b"short", b"\x7fELF").is_err());
        assert!(archive(&mut &b"070701"[..]).is_err());
    }
}
