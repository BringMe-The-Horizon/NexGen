use crate::funds_store::{Entry, Store};
use crate::{archive, wire::ra2yr::GameState};
use anyhow::Result;
use serde_json::json;
use std::{collections::HashMap, fs::File, io::Write, path::Path, time::Duration};
use windows_sys::Win32::System::Console::*;
#[derive(Default)]
pub struct Funds {
    buildings: HashMap<u32, (bool, bool)>,
    next: u32,
    session: Option<u64>,
}
fn formatted(value: f64) -> String {
    let integer = format!("{:.0}", value.round_ties_even().abs());
    let mut out = if value < 0. {
        "-".to_owned()
    } else {
        String::new()
    };
    for (i, c) in integer.char_indices() {
        if i > 0 && (integer.len() - i) % 3 == 0 {
            out.push(',');
        }
        out.push(c);
    }
    out
}
fn line(
    h: &crate::wire::ra2yr::House,
    f: Option<&Entry>,
    frame: u32,
    counts: (usize, usize),
) -> String {
    let f = f.filter(|p| p.horizon == 1260);
    let money = if h.economy_telemetry_version > 0 {
        h.available_money
    } else {
        h.money
    };
    let mut flags = vec![];
    if h.current_player {
        flags.push("← 你".into());
    }
    if h.defeated {
        flags.push("已出局".into());
    } else if let Some(p) = f {
        if p.source == "warming" {
            flags.push("采样中".into());
        } else if let Some(first) = p.first {
            flags.push(format!("约{}帧后缺钱", first.saturating_sub(frame)));
        }
    } else {
        flags.push("无共享预测".into());
    }
    let inc = f.map_or_else(
        || "—".into(),
        |p| format!("+{}", formatted(p.numbers[6] * 15.)),
    );
    let out = f.map_or_else(
        || "—".into(),
        |p| format!("-{}", formatted(p.numbers[7] * 15.)),
    );
    let pred = f
        .filter(|_| !h.defeated)
        .map_or_else(|| "—".into(), |p| formatted(p.numbers[1]));
    format!(
        "{:>2} {:<13.13} {:<14.14} {:>9} {:>8} {:>8} {:>10} {:>5} {:>4} {:>4}  {}",
        h.array_index,
        h.name,
        h.faction,
        formatted(f64::from(money)),
        inc,
        out,
        pred,
        h.power_output - h.power_drain,
        counts.0,
        counts.1,
        flags.join(" / ")
    )
}
impl Funds {
    pub fn new(initial: &GameState) -> Self {
        Self {
            buildings: initial
                .object_types
                .iter()
                .filter(|t| t.r#type == 7)
                .map(|t| {
                    (
                        t.pointer_self,
                        (t.name.contains("Refinery"), t.name.contains("War Factory")),
                    )
                })
                .collect(),
            ..Default::default()
        }
    }
    pub fn observe(&mut self, s: &GameState, path: &Path, store: Option<&Store>) -> Result<()> {
        if self.session == Some(s.economy_session_id) && s.current_frame < self.next {
            return Ok(());
        }
        self.session = Some(s.economy_session_id);
        self.next = s.current_frame.saturating_add(15);
        let mut counts = HashMap::<u32, (usize, usize)>::new();
        for obj in &s.objects {
            if obj.object_type != 6 || obj.in_limbo {
                continue;
            }
            if let Some(&(refinery, factory)) = self.buildings.get(&obj.pointer_technotypeclass) {
                let pair = counts.entry(obj.pointer_house).or_default();
                pair.0 += refinery as usize;
                pair.1 += factory as usize;
            }
        }
        let mut lines=vec![
            format!("NexGen     第 {} 帧     1T 为 1,260 帧（84 游戏秒）",s.current_frame),
            "席  玩家          国家                 资金   收入/秒  支出/秒      1T 后  电力 矿厂 重工  状态".into()
        ];
        let mut players = s
            .houses
            .iter()
            .filter(|h| {
                !matches!(h.name.as_str(), "Neutral" | "Special")
                    && !matches!(h.faction.as_str(), "Neutral" | "Special")
            })
            .collect::<Vec<_>>();
        players.sort_by_key(|h| h.array_index);
        for h in players {
            let read = store.and_then(|store| {
                store.read(
                    h.array_index,
                    h.self_,
                    s.economy_session_id,
                    s.current_frame,
                )
            });
            lines.push(line(
                h,
                read.as_ref(),
                s.current_frame,
                counts.get(&h.self_).copied().unwrap_or_default(),
            ));
        }
        lines.push("收支与 1T 后余额取自电脑当前生产预算。未接管或数据过期时显示 —。".into());
        archive::save(path, &json!({"frame":s.current_frame,"lines":lines}))
    }
}
pub fn display(path: &Path, log: &mut File) -> Result<()> {
    let title: Vec<u16> = "NexGen 资金面板"
        .encode_utf16()
        .chain(Some(0))
        .collect();
    unsafe {
        SetConsoleTitleW(title.as_ptr());
    }
    let mut last = None;
    loop {
        if let Ok(data) = archive::read(path) {
            if last != data["frame"].as_u64() {
                last = data["frame"].as_u64();
                unsafe {
                    SetConsoleCursorPosition(GetStdHandle(STD_OUTPUT_HANDLE), COORD { X: 0, Y: 0 });
                }
                if let Some(rows) = data["lines"].as_array() {
                    for row in rows {
                        println!("{:<96}", row.as_str().unwrap_or(""));
                    }
                }
                writeln!(log, "f={last:?}")?;
            }
        }
        std::thread::sleep(Duration::from_millis(350));
    }
}

#[cfg(test)]
#[test]
fn cash_panel_matches_canonical_results() {
    let mut p = crate::wire::ra2yr::House {
        self_: 0xf1234567,
        array_index: 2,
        name: "Bot".into(),
        faction: "Arabs".into(),
        money: 3000,
        ..Default::default()
    };
    let mut sample = crate::funds_store::tests::sample();
    let render = |p: &crate::wire::ra2yr::House, f: Option<&Entry>| line(p, f, 300, (2, 3));
    let row = render(&p, Some(&sample));
    assert!(row.contains("1,735") && row.contains("450帧后缺钱") && row.contains("Arabs"));
    sample.horizon = 630;
    for f in [None, Some(&sample)] {
        let text = render(&p, f);
        assert!(text.contains("无共享预测") && !text.contains("1,735"));
    }
    p.economy_telemetry_version = 1;
    p.available_money = 5432;
    assert!(render(&p, None).contains("5,432") && !render(&p, None).contains("3,000"));
    p.economy_telemetry_version = 0;
    assert!(render(&p, None).contains("3,000"));
}
