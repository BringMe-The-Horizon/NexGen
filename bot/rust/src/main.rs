#![allow(dead_code)]
mod wire {
    include!(concat!(env!("OUT_DIR"), "/ra2yrproto.rs"));
    pub mod ra2yr {
        include!(concat!(env!("OUT_DIR"), "/ra2yrproto.ra2yr.rs"));
    }
    pub mod commands {
        include!(concat!(env!("OUT_DIR"), "/ra2yrproto.commands.rs"));
    }
}
mod archive;
#[cfg(test)]
mod archive_tests;
mod brain;
mod bridge;
#[cfg(test)]
mod checks;
mod config;
mod live;
mod nav;
mod panel;
mod funds_store;
mod special;
use anyhow::Result;
use std::{env, fs::File, io::Write, path::PathBuf};
fn main() -> Result<()> {
    let args: Vec<_> = env::args().collect();
    let val = |key: &str| args.windows(2).find(|v| v[0] == key).map(|v| v[1].clone());
    let game = PathBuf::from(val("--game-dir").unwrap_or_else(|| "YURI".into()));
    let out = val("--out")
        .map(PathBuf::from)
        .unwrap_or_else(|| game.clone());
    if args.get(1).is_some_and(|x|x=="compile-rules") {
        anyhow::ensure!(args.len()==4,"compile-rules <flattened rulesmd.ini> <new NexGen.rules>");
        return config::rules_layer::export(std::path::Path::new(&args[2]),std::path::Path::new(&args[3]));
    }
    if args.get(1).is_some_and(|x| x == "check") {
        return archive::check(&env::current_dir()?);
    }
    let mut file = File::create(
        val("--log")
            .map(PathBuf::from)
            .unwrap_or_else(|| out.join("rust.log")),
    )?;
    let panel = val("--panel").map(PathBuf::from);
    let r = match args.get(1).map(|x| x.as_str()) {
        Some("money") => panel::display(
            panel.as_deref().ok_or_else(|| anyhow::anyhow!("--panel"))?,
            &mut file,
        ),
        Some("play") => live::play(
            &game,
            &out,
            val("--frames").unwrap_or_default().parse().unwrap_or(0),
            val("--seconds").unwrap_or_default().parse().unwrap_or(0),
            &mut file,
            panel.as_deref(),
        ),
        _ => anyhow::bail!("play, money or check"),
    };
    if let Err(e) = &r {
        writeln!(file, "ERROR {e:?}")?;
    }
    r
}
