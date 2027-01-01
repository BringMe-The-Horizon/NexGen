use crate::config::{get, ini};
use anyhow::{ensure, Context, Result};
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use std::{
    fs::{self, File},
    io,
    os::windows::ffi::OsStrExt,
    path::{Path, PathBuf},
    time::UNIX_EPOCH,
};
use windows_sys::Win32::{
    Foundation::SYSTEMTIME,
    Storage::FileSystem::{MoveFileExW, MOVEFILE_REPLACE_EXISTING, MOVEFILE_WRITE_THROUGH},
    System::SystemInformation::GetSystemTime,
};
pub fn now() -> String {
    unsafe {
        let mut t: SYSTEMTIME = std::mem::zeroed();
        GetSystemTime(&mut t);
        format!(
            "{:04}-{:02}-{:02}T{:02}:{:02}:{:02}.{:03}Z",
            t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds
        )
    }
}
fn fingerprint(p: &Path) -> Result<Value> {
    if !p.exists() {
        return Ok(Value::Null);
    }
    let mut f = File::open(p)?;
    let m = f.metadata()?;
    let mut hash = Sha256::new();
    io::copy(&mut f, &mut hash)?;
    let end = f.metadata()?;
    ensure!(
        m.len() == end.len() && m.modified()? == end.modified()?,
        "file changed during hash {}",
        p.display()
    );
    Ok(
        json!({"size":m.len(),"mtime_ns":m.modified()?.duration_since(UNIX_EPOCH)?.as_nanos()as u64,"sha256":format!("{:x}",hash.finalize())}),
    )
}
fn copy(src: &Path, dst: &Path) -> Result<Value> {
    use std::sync::atomic::{AtomicU64, Ordering};
    static SERIAL: AtomicU64 = AtomicU64::new(0);
    let source = fingerprint(src)?;
    if source.is_null() {
        return Ok(source);
    }
    let same = |v: &Value| v["size"] == source["size"] && v["sha256"] == source["sha256"];
    if dst.try_exists()? {
        let existing = fingerprint(dst)?;
        ensure!(same(&existing), "immutable archive {}", dst.display());
        return Ok(existing);
    }

    // Only a validated file becomes visible under the final name. A new file
    // from a concurrent writer must also survive the commit.
    let parent = dst.parent().context("archive parent")?;
    fs::create_dir_all(parent)?;
    let serial = SERIAL.fetch_add(1, Ordering::Relaxed);
    let stamp = std::time::SystemTime::now().duration_since(UNIX_EPOCH)?.as_nanos();
    let tmp = parent.join(format!(".copy-{}-{stamp}-{serial}", std::process::id()));
    drop(File::create_new(&tmp)?);
    let result = (|| -> Result<Value> {
        fs::copy(src, &tmp)?;
        let copied = fingerprint(&tmp)?;
        ensure!(
            same(&copied) && fingerprint(src)? == source,
            "unstable snapshot {}",
            src.display()
        );
        let wide = |p: &Path| p.as_os_str().encode_wide().chain(Some(0)).collect::<Vec<_>>();
        let ok = unsafe {
            MoveFileExW(wide(&tmp).as_ptr(), wide(dst).as_ptr(), MOVEFILE_WRITE_THROUGH)
        };
        if ok == 0 {
            return Err(io::Error::last_os_error().into());
        }
        Ok(copied)
    })();
    if result.is_err() {
        let _ = fs::remove_file(tmp);
    }
    result
}
fn operation_lock(store: &Path) -> Result<File> {
    use std::io::Write;
    fs::create_dir_all(store)?;
    let mut guard = File::options().create(true).truncate(false).read(true).write(true)
        .open(store.join(".archive.lock"))?;
    guard.try_lock().context("archive busy")?;
    if guard.metadata()?.len() == 0 {
        guard.write_all(b"0")?;
    }
    Ok(guard)
}
fn integrity(p: &Path) -> &'static str {
    if let Ok(f) = File::open(p) {
        if f.metadata().is_ok_and(|m| m.len() == 0) {
            return "empty";
        }
        if io::copy(&mut flate2::read::MultiGzDecoder::new(f), &mut io::sink()).is_ok() {
            return "complete_gzip";
        }
    }
    "partial_or_invalid_gzip"
}
pub fn read(p: &Path) -> Result<Value> {
    let data = fs::read(p)?;
    Ok(serde_json::from_slice(
        data.strip_prefix(&[239, 187, 191]).unwrap_or(&data),
    )?)
}
pub fn save(p: &Path, v: &Value) -> Result<()> {
    let tmp = p.with_extension(format!("tmp.{}", std::process::id()));
    fs::write(&tmp, serde_json::to_vec_pretty(v)?)?;
    let wide = |s: &Path| {
        s.as_os_str()
            .encode_wide()
            .chain(Some(0))
            .collect::<Vec<_>>()
    };
    let ok = unsafe {
        MoveFileExW(
            wide(&tmp).as_ptr(),
            wide(p).as_ptr(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH,
        )
    };
    if ok == 0 {
        return Err(io::Error::last_os_error().into());
    }
    Ok(())
}
fn valid(session: &str) -> Result<()> {
    ensure!(
        (1..=100).contains(&session.len())
            && session
                .bytes()
                .all(|c| c.is_ascii_alphanumeric() || c == b'-' || c == b'_'),
        "invalid session"
    );
    Ok(())
}
fn safe(game: &Path, s: &str) -> Result<PathBuf> {
    let name = Path::new(s);
    ensure!(
        !s.is_empty()
            && name.components().all(|p| matches!(
                p,
                std::path::Component::Normal(_) | std::path::Component::CurDir
            )),
        "unexpected game path"
    );
    Ok(game.join(name))
}
pub fn prepare(game: &Path, session: &str) -> Result<()> {
    valid(session)?;
    let store = game.join("Client/RA2AI/Records");
    let _lock = operation_lock(&store)?;
    let dir = store.join(session);
    ensure!(!dir.try_exists()?, "archive already exists {}", dir.display());
    let pending = store.join(".pending.json");
    let latest = store.join(".latest.json");
    if pending.exists() {
        finalize_locked(
            game,
            read(&pending)?["session"]
                .as_str()
                .context("invalid pending session")?,
            false,
            "recovered_before_next_launch",
        )?;
    }
    let cfg = read(&game.join("ra2yrcpp.json"))?;
    let source = safe(
        game,
        cfg["recordFilename"].as_str().context("recordFilename")?,
    )?;
    let base = fingerprint(&source)?;
    let prior = if latest.exists() {
        read(&latest)?
    } else {
        Value::Null
    };
    if !base.is_null() && prior["source_fingerprint"]["sha256"] != base["sha256"] {
        let orphan = format!(
            "unassigned-{}-{}",
            now().replace([':', '.', '-'], ""),
            std::process::id()
        );
        let dir = store.join(&orphan);
        fs::create_dir(&dir)?;
        let file = dir.join("record.pb.gz");
        let record = copy(&source, &file)?;
        save(
            &dir.join("manifest.json"),
            &json!({"version":1,"session":orphan,"state":"legacy_unassigned",
                "archived_utc":now(),"record":record,"record_integrity":integrity(&file),
                "record_source":source,"source_fingerprint":base,
                "map_identity":"unknown; current lobby map deliberately not attached",
                "log_identity":"unknown; existing logs deliberately not attached"}),
        )?;
        save(
            &latest,
            &json!({"session":orphan,"source_fingerprint":base}),
        )?;
    }
    fs::create_dir(&dir)?;
    let mut files = json!({});
    for n in [
        "spawn.ini",
        "ra2yrcpp.json",
        "Maneuver.xlsx",
        "NexGen.ini",
        "ModeSelect.xlsx",
        "DevMode.xlsx",
        "UnitScore.xlsx",
        "CounterProduction.xlsx",
        "Defense.xlsx",
        "SpecialTasks.xlsx",
        "SuperWeapons.ini",
    ] {
        let h = copy(&game.join(n), &dir.join(n))?;
        if !h.is_null() {
            files[n] = h;
        }
    }
    for tier in crate::config::policy_books::TIERS {
        for book in crate::config::policy_books::BOOKS {
            let n = crate::config::policy_books::variant(book, tier);
            let h = copy(&game.join(&n), &dir.join(&n))?;
            if !h.is_null() { files[&n] = h; }
        }
    }
    let sp = ini(&game.join("spawn.ini"))?;
    let scenario = get(&sp, "Settings", "Scenario");
    let map = safe(game, scenario)?;
    files["map.ini"] = copy(&map, &dir.join("map.ini"))?;
    ensure!(!files["map.ini"].is_null(), "missing map");
    let manifest = json!({"version":1,"session":session,"state":"prepared","started_utc":now(),"record_source":source,
   "baseline":base,"files":files,"map":{"scenario":scenario,"source":map,"snapshot":"map.ini","sha256":files["map.ini"]["sha256"]},
   "bot_log":format!("{session}-bot.log"),"money_log":format!("{session}-money.log"),"identity_source":"Rust launcher before game start","warning":"Telemetry only. A partial recording may end abruptly."});
    save(&dir.join("manifest.json"), &manifest)?;
    save(&pending, &json!({"session":session}))
}
pub fn finalize(game: &Path, session: &str, complete: bool, reason: &str) -> Result<()> {
    valid(session)?;
    let _lock = operation_lock(&game.join("Client/RA2AI/Records"))?;
    finalize_locked(game, session, complete, reason)
}
fn finalize_locked(game: &Path, session: &str, complete: bool, reason: &str) -> Result<()> {
    valid(session)?;
    let store = game.join("Client/RA2AI/Records");
    let dir = store.join(session);
    let pending = store.join(".pending.json");
    let path = dir.join("manifest.json");
    let mut m = read(&path)?;
    if matches!(m["state"].as_str(), Some("prepared" | "finalizing")) {
        let source = PathBuf::from(m["record_source"].as_str().context("missing source")?);
        ensure!(source.parent() == Some(game), "invalid record source");
        let current = fingerprint(&source)?;
        if !current.is_null() && current != m["baseline"] {
            m["state"] = json!("finalizing");
            save(&path, &m)?;
            let dest = dir.join("record.pb.gz");
            m["record"] = copy(&source, &dest)?;
            m["record_integrity"] = json!(integrity(&dest));
            for n in [
                "NexGen.log",
                "ra2yrcpp.log",
                "nx_building_specs.txt",
                "nx_footprints.txt",
            ] {
                let v = copy(&game.join(n), &dir.join(n))?;
                if !v.is_null() {
                    m["files"][n] = v
                }
            }
            m["state"] = json!(if complete && m["record_integrity"] == "complete_gzip" {
                "complete"
            } else {
                "partial"
            });
            save(
                &store.join(".latest.json"),
                &json!({"session":session,"source_fingerprint":current}),
            )?;
        } else {
            m["state"] = json!("no_new_record");
            m["record_integrity"] = json!("not_created");
        }
        for suffix in ["bot", "money"] {
            let name = format!("{session}-{suffix}.log");
            let v = copy(
                &game.join("Client/RA2AI/Logs").join(&name),
                &dir.join(&name),
            )?;
            if !v.is_null() {
                m["files"][&name] = v;
            }
        }
        m["ended_utc"] = json!(now());
        m["end_reason"] = json!(reason);
        m["confirmed_game_exit"] = json!(complete);
        m["source_fingerprint"] = current;
        save(&path, &m)?;
    }
    if pending.exists() && read(&pending)?["session"] == session {
        fs::remove_file(&pending)?
    }
    Ok(())
}
fn rules(data: &[u8]) -> Vec<u8> {
    // Match the byte-level key and section rules used by check_mp.py.
    // bytes.strip includes vertical tab and leaves non-ASCII bytes alone.
    fn strip(mut s: &[u8]) -> &[u8] {
        while let [b' ' | b'\t'..=b'\r', rest @ ..] = s {
            s = rest;
        }
        while let [rest @ .., b' ' | b'\t'..=b'\r'] = s {
            s = rest;
        }
        s
    }
    let mut chat = false;
    let mut out = Vec::with_capacity(data.len());
    for (i, line) in data.split(|&c| c == b'\n').enumerate() {
        let content = if i == 0 {
            line.strip_prefix(b"\xef\xbb\xbf").unwrap_or(line)
        } else {
            out.push(b'\n');
            line
        };
        let section = strip(content);
        if section.starts_with(b"[") {
            chat = section.eq_ignore_ascii_case(b"[Chat]");
        } else if chat {
            if let Some(pos) = line.iter().position(|&c| c == b'=') {
                let key = strip(&line[..pos]);
                let default: Option<&[u8]> = match key {
                    b"Enabled" | b"StrongLanguage" | b"HotkeyHints" | b"MatchEvents" => Some(b"yes"),
                    b"Language" => Some(b"zh"),
                    b"Diagnostics" => Some(b"no"),
                    _ => None,
                };
                if let Some(value) = default {
                    out.extend_from_slice(key);
                    out.push(b'=');
                    out.extend_from_slice(value);
                    if line.ends_with(b"\r") {
                        out.push(b'\r');
                    }
                    continue;
                }
            }
        }
        out.extend_from_slice(line);
    }
    out
}
pub fn check(root: &Path) -> Result<()> {
    let manifest = read(&root.join("mp-files.json"))?;
    let files = manifest["files"].as_object().context("manifest")?;
    let mut hash = Sha256::new();
    let mut diff = 0;
    for (name, wanted) in files {
        let p = safe(root, name)?;
        let actual = if !p.is_file() {
            "-".into()
        } else if name == "YURI/NexGen.ini" {
            format!("{:x}", Sha256::digest(rules(&fs::read(p)?)))
        } else {
            fingerprint(&p)?["sha256"].as_str().unwrap().to_string()
        };
        hash.update(format!("{name}\0{actual}\n"));
        if *wanted != actual {
            diff += 1;
            println!("文件差异 {name}");
        }
    }
    println!(
        "{}  核对码 {:16}  共 {} 项",
        manifest["version"],
        &format!("{:X}", hash.finalize())[..16],
        files.len()
    );
    ensure!(diff == 0, "有 {diff} 项差异，请与房主核对。");
    println!("联机核心文件核对通过。地图仍须一致。");
    Ok(())
}

#[test]
fn chat_fingerprint_changes_only_recognized_byte_keys() {
    let lines = b"\xef\xbb\xbf\x0b[CHAT]\r\n\x0bLanguage \t=de\nEnabled=0\r";
    assert_eq!(rules(lines), b"\xef\xbb\xbf\x0b[CHAT]\r\nLanguage=zh\nEnabled=yes\r");
    for data in [
        b"\xef\xbb\xbf\xef\xbb\xbf[Chat]\nEnabled=0\n".as_slice(),
        b"\n\xef\xbb\xbf[Chat]\nEnabled=0",
        b"[Chat]\n\xef\xbb\xbfEnabled=0\n\xc2\xa0Enabled=0",
        b"[Chat]\n\xe3\x80\x80Enabled=0\nlanguage=en\r\n",
        b"[Chat]\n\xffEnabled=0\n[Game]\nEnabled=no\r",
    ] {
        assert_eq!(rules(data), data);
    }
}
