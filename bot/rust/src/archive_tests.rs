use super::archive::*;
use std::fs;
use std::io::Write;
#[test]
fn archive_recovery() {
    let folder = std::env::temp_dir().join(format!(
        "NexGenMP-archive-{}-{}",
        std::process::id(),
        now().replace(':', "")
    ));
    fs::create_dir(&folder).unwrap();
    fs::write(
        folder.join("spawn.ini"),
        b"[Settings]\nScenario=spawnmap.ini\n",
    )
    .unwrap();
    fs::write(folder.join("spawnmap.ini"), b"first").unwrap();
    fs::write(
        folder.join("ra2yrcpp.json"),
        br#"{"recordFilename":"record.pb.gz"}"#,
    )
    .unwrap();
    assert!(prepare(&folder, "../another").is_err());
    prepare(&folder, "old").unwrap();
    fs::write(folder.join("record.pb.gz"), b"partial").unwrap();
    fs::write(folder.join("spawnmap.ini"), b"second").unwrap();
    prepare(&folder, "new").unwrap();
    let root = folder.join("Client/RA2AI/Records");
    assert_eq!(fs::read(root.join("old/map.ini")).unwrap(), b"first");
    assert_eq!(
        read(&root.join("old/manifest.json")).unwrap()["state"],
        "partial"
    );
    let mut z = flate2::write::GzEncoder::new(Vec::new(), flate2::Compression::fast());
    z.write_all(b"final").unwrap();
    fs::write(folder.join("record.pb.gz"), z.finish().unwrap()).unwrap();
    finalize(&folder, "new", true, "test").unwrap();
    finalize(&folder, "new", true, "test").unwrap();
    assert_eq!(
        read(&root.join("new/manifest.json")).unwrap()["state"],
        "complete"
    );
    assert!(!root.join(".pending.json").exists());
    assert_eq!(fs::read(root.join("new/map.ini")).unwrap(), b"second");
    let path = folder.canonicalize().unwrap();
    assert_eq!(
        path.parent().unwrap(),
        std::env::temp_dir().canonicalize().unwrap()
    );
    assert!(path
        .file_name()
        .unwrap()
        .to_string_lossy()
        .starts_with("NexGenMP-archive-"));
    fs::remove_dir_all(path).unwrap();
}
