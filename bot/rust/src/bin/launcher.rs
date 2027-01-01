#![windows_subsystem = "windows"]
#![allow(dead_code)]
#[path = "../archive.rs"]
mod archive;
#[path = "../config.rs"]
mod config;
use anyhow::{ensure, Context, Result};
use config::{get, yes, policy_books};
use std::{
    env,
    fs::{self, OpenOptions},
    io::Write,
    os::windows::{io::AsRawHandle, process::CommandExt},
    path::Path,
    process::{Child, Command},
    ptr::{null, null_mut},
    thread::sleep,
    time::{Duration, Instant},
};
use windows_sys::Win32::{
    Foundation::*,
    NetworkManagement::IpHelper::*,
    System::{Diagnostics::ToolHelp::*, JobObjects::*, Threading::*},
    UI::WindowsAndMessaging::*,
};
const OPTIONS: [&str; 12] = [
    "-SPAWN",
    // The two House AI selectors shared with Ares must run first.
    // Pass other houses on to the original handlers.
    "-i=NexGen.dll",
    "-i=Ares.dll",
    "-i=CnCNet-Spawner.dll",
    "-i=Phobos.dll",
    "-i=libra2yrcpp.dll",
    "gamemd-spawn.exe",
    "-SPAWN",
    "-LOG",
    "-CD",
    "-Include",
    "-Inheritance",
];
fn game_args() -> String {
    OPTIONS
        .join(" ")
        .replace("gamemd-spawn.exe", "\"gamemd-spawn.exe\"")
}
fn wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain(Some(0)).collect()
}
struct Owned(HANDLE);
impl Drop for Owned {
    fn drop(&mut self) {
        unsafe {
            CloseHandle(self.0);
        }
    }
}
impl Owned {
    fn wrap(h: HANDLE) -> Result<Self> {
        if h.is_null() || h == INVALID_HANDLE_VALUE {
            return Err(std::io::Error::last_os_error().into());
        }
        Ok(Self(h))
    }
    fn job() -> Result<Self> {
        unsafe {
            let job = Self::wrap(CreateJobObjectW(null(), null()))?;
            let mut limits: JOBOBJECT_EXTENDED_LIMIT_INFORMATION = std::mem::zeroed();
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            ensure!(
                SetInformationJobObject(
                    job.0,
                    JobObjectExtendedLimitInformation,
                    &limits as *const _ as _,
                    std::mem::size_of_val(&limits) as _
                ) != 0,
                "job limits"
            );
            Ok(job)
        }
    }
    fn spawn(&self, c: &mut Command, visible: bool) -> Result<Child> {
        let mut child = c
            .creation_flags(if visible {
                CREATE_NEW_CONSOLE
            } else {
                CREATE_NO_WINDOW
            })
            .spawn()?;
        if unsafe { AssignProcessToJobObject(self.0, child.as_raw_handle()) } == 0 {
            let err = std::io::Error::last_os_error();
            let _ = child.kill();
            let _ = child.wait();
            return Err(err.into());
        }
        Ok(child)
    }
    fn alive(&self) -> bool {
        unsafe { WaitForSingleObject(self.0, 0) == WAIT_TIMEOUT }
    }
}
fn find(game: &Path, name: &str) -> Result<Option<Owned>> {
    unsafe {
        let snapshot = Owned::wrap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0))?;
        let file = game.join(name).canonicalize()?;
        let mut e: PROCESSENTRY32W = std::mem::zeroed();
        e.dwSize = std::mem::size_of_val(&e) as _;
        let mut ok = Process32FirstW(snapshot.0, &mut e);
        while ok != 0 {
            let exe = String::from_utf16_lossy(
                &e.szExeFile[..e
                    .szExeFile
                    .iter()
                    .position(|&c| c == 0)
                    .unwrap_or(e.szExeFile.len())],
            );
            if exe.eq_ignore_ascii_case(name) {
                if let Ok(p) = Owned::wrap(OpenProcess(
                    PROCESS_QUERY_LIMITED_INFORMATION | 0x00100000,
                    0,
                    e.th32ProcessID,
                )) {
                    let mut buf = [0u16; 32768];
                    let mut len = buf.len() as u32;
                    if QueryFullProcessImageNameW(p.0, 0, buf.as_mut_ptr(), &mut len) != 0 {
                        let real = String::from_utf16_lossy(&buf[..len as usize]);
                        if Path::new(&real).canonicalize().is_ok_and(|p| {
                            p.to_string_lossy()
                                .eq_ignore_ascii_case(&file.to_string_lossy())
                        }) {
                            return Ok(Some(p));
                        }
                    }
                }
            }
            ok = Process32NextW(snapshot.0, &mut e);
        }
        Ok(None)
    }
}
fn listening(port: u16) -> Result<Option<u32>> {
    unsafe {
        let mut len = 0u32;
        for _ in 0..4 {
            let mut buf = vec![0u32; ((len as usize + 3) / 4).max(1)];
            let rc = GetExtendedTcpTable(
                buf.as_mut_ptr().cast(),
                &mut len,
                0,
                2,
                TCP_TABLE_OWNER_PID_LISTENER,
                0,
            );
            if rc == ERROR_INSUFFICIENT_BUFFER {
                continue;
            }
            ensure!(rc == 0, "TCP table error {rc}");
            for r in buf[1..].chunks_exact(6).take(buf[0] as usize) {
                if u16::from_be(r[2] as u16) == port {
                    return Ok(Some(r[5]));
                }
            }
            return Ok(None);
        }
        anyhow::bail!("TCP table unavailable")
    }
}
struct Session {
    record: bool,
    port: u16,
    host: bool,
    net: bool,
    seat: u32,
}
fn check(game: &Path) -> Result<Session> {
    for name in [
        "Syringe_orig.exe",
        "gamemd-spawn.exe",
        "Ares.dll",
        "CnCNet-Spawner.dll",
        "Phobos.dll",
        "libra2yrcpp.dll",
        "NexGen.dll",
        "NexGen.ini",
        "ra2yrcpp.json",
        "spawn.ini",
        "ModeSelect.xlsx",
        "DevMode.xlsx",
        "CounterProduction.xlsx",
        "UnitScore.xlsx",
        policy_books::DEFENSE,
        policy_books::SPECIAL,
        policy_books::MANEUVER,
        "SuperWeapons.ini",
        "../bot/nexgen-rust.exe",
        "../bot/ai/combat/path_kernel.dll",
        "../bot/ai/combat/combat_kernel.dll",
        "../bot/ai/combat/terrain_kernel.dll",
        if game.join(config::rules_layer::PACK).is_file(){config::rules_layer::PACK}else{config::rules_layer::BASE},
        "Blowfish.dll",
        "gamemd-spawn.exe.manifest",
    ] {
        ensure!(game.join(name).is_file(), "缺少文件 {name}")
    }
    let sp = config::ini(&game.join("spawn.ini"))?;
    let setting = |key| get(&sp, "Settings", key);
    let players = setting("PlayerCount").parse::<u32>()?;
    ensure!((1..=8).contains(&players), "房间人数无效");
    let net = players > 1;
    let mut host = !net;
    let mut seat = 0;
    if net {
        let ai = setting("AIPlayers").parse::<u32>()?;
        let role = setting("Host").to_ascii_lowercase();
        seat = setting("NexGenHostHouse").parse()?;
        ensure!(
            ai <= 8 - players
                && seat < players
                && matches!(role.as_str(), "yes" | "true" | "1" | "no" | "false" | "0"),
            "联机房主或电脑位置无效"
        );
        host = yes(&role) && ai > 0;
    }
    let port = archive::read(&game.join("ra2yrcpp.json"))?["port"]
        .as_u64()
        .context("port")?
        .try_into()?;
    ensure!(port > 0 && (!host || port == 14521), "AI 端口配置错误");
    ensure!(listening(port)?.is_none(), "端口 {port} 正在使用");
    ensure!(game.join(setting("Scenario")).is_file(), "找不到本局地图");
    for n in ["gamemd-spawn.exe", "Syringe_orig.exe"] {
        ensure!(find(game, n)?.is_none(), "本目录有正在运行的对局")
    }
    let choice = setting("NexGenSaveReplay");
    Ok(Session {
        record: choice.is_empty() || yes(choice),
        net,
        host,
        seat,
        port,
    })
}
fn run(args: &[String]) -> Result<i32> {
    let val = |key: &str| args.windows(2).find(|a| a[0] == key).map(|a| a[1].as_str());
    let checking = args.iter().any(|x| x == "--check-only");
    let here = env::current_exe()?;
    let game = here.parent().context("game path")?;
    let seconds = val("--seconds").unwrap_or("2147483647").parse::<u32>()?;
    ensure!(seconds > 0, "--seconds");
    ensure!(checking || val("--game-dir").is_none(), "不能覆盖运行目录");
    if checking {
        let game = val("--game-dir").map(Path::new).unwrap_or(game);
        let result = check(game);
        let status = match &result {
            Ok(s) => format!(
                "Network={} Bot={} HostHouse={} LocalPort={} SaveReplay={}\r\nPASS",
                s.net, s.host, s.seat, s.port, s.record
            ),
            Err(e) => format!("FAIL {e:#}"),
        };
        fs::write(
            val("--report").context("missing --report")?,
            format!(
                "NexGen launcher\r\nGameDir={}\r\nGameArguments={}\r\n{status}\r\n",
                game.display(),
                game_args()
            ),
        )?;
        result?;
        return Ok(0);
    }
    let s = check(game)?;
    let key = if s.host {
        "Local\\RA2AI.GameLauncher".into()
    } else {
        format!("Local\\RA2AI.GameLauncher.peer.{}", s.port)
    };
    let _mutex = unsafe {
        let m = Owned::wrap(CreateMutexW(null(), 1, wide(&key).as_ptr()))?;
        ensure!(GetLastError() != ERROR_ALREADY_EXISTS, "已有对局正在运行");
        m
    };
    let s = check(game)?;
    // The actual in-game display is drawn locally on every client. The
    // older, separate diagnostic console is now an explicit local opt-in.
    let money = !s.net && args.iter().any(|x| x == "--money-panel")
        && !args.iter().any(|x| x == "--no-money-panel");
    let logs = game.join("Client/RA2AI/Logs");
    fs::create_dir_all(&logs)?;
    let mut log = OpenOptions::new()
        .create(true)
        .append(true)
        .open(logs.join("launcher.log"))?;
    let mut note = |msg: &str| {
        let _ = writeln!(log, "{} {msg}", archive::now());
    };
    let job = Owned::job()?;
    let session = format!(
        "{}-{}",
        archive::now().replace([':', '.'], ""),
        std::process::id()
    );
    note(&format!(
        "SESSION START {session} bot={} net={} money={money} record={}",
        s.host, s.net, s.record
    ));
    let mut native = policy_books::NativeSnapshot::start(game).context("Maneuver.xlsx")?;
    let mut native_issue = None;
    // Keep the last replay and the archive index untouched on opt-out.
    if s.record {
        archive::prepare(game, &session)?;
    }
    let mut injector = Command::new(game.join("Syringe_orig.exe"))
        .current_dir(game)
        .env("NEXGEN_SAVE_REPLAY", if s.record { "1" } else { "0" })
        .raw_arg(game_args())
        .spawn()?;
    let mut proc = None;
    let result = (|| -> Result<i32> {
        let start = Instant::now();
        loop {
            if proc.is_none() {
                proc = find(game, "gamemd-spawn.exe")?
            }
            if let (Some(g), Some(pid)) = (&proc, listening(s.port)?) {
                ensure!(unsafe { GetProcessId(g.0) } == pid, "端口进程不属于本局");
                break;
            }
            if start.elapsed().as_secs() > 3
                && injector.try_wait()?.is_some()
                && proc.as_ref().is_none_or(|p| !p.alive())
            {
                anyhow::bail!("游戏在接口就绪之前退出")
            }
            ensure!(start.elapsed().as_secs() < 300, "等待游戏接口超时");
            sleep(Duration::from_millis(200));
        }
        let base = game.parent().context("root")?.join("bot");
        let exe = base.join("nexgen-rust.exe");
        let panel = logs.join(format!("{session}-funds.json"));
        let mut children = vec![];
        if s.host {
            let bot = job.spawn(
                Command::new(&exe)
                    .current_dir(&base)
                    .arg("play")
                    .arg("--game-dir")
                    .arg(game)
                    .arg("--seconds")
                    .arg(seconds.to_string())
                    .arg("--log")
                    .arg(logs.join(format!("{session}-bot.log")))
                    .arg("--panel")
                    .arg(&panel),
                false,
            )?;
            note(&format!("Rust AI PID {}", bot.id()));
            children.push(bot);
        }
        if money {
            match job.spawn(
                Command::new(&exe)
                    .current_dir(&base)
                    .arg("money")
                    .arg("--panel")
                    .arg(&panel)
                    .arg("--log")
                    .arg(logs.join(format!("{session}-money.log"))),
                true,
            ) {
                Ok(child) => {
                    note(&format!("Rust panel PID {}", child.id()));
                    children.push(child)
                }
                Err(e) => note(&format!("panel failed {e}")),
            }
        }
        while proc.as_ref().is_some_and(|p| p.alive()) || injector.try_wait()?.is_none() {
            let issue = native.refresh(game).err().map(|e| format!("{e:#}"));
            if issue != native_issue {
                match &issue {
                    Some(reason) => note(&format!("Maneuver.xlsx retained last native settings: {reason}")),
                    None => note("Maneuver.xlsx native settings restored"),
                }
                native_issue = issue;
            }
            children.retain_mut(|c| match c.try_wait() {
                Ok(Some(exit)) => {
                    note(&format!("helper {} exited {exit}", c.id()));
                    false
                }
                _ => true,
            });
            sleep(Duration::from_millis(250));
        }
        Ok(injector.wait()?.code().unwrap_or(1))
    })();
    drop(job);
    if s.record && injector.try_wait()?.is_some() && find(game, "gamemd-spawn.exe")?.is_none() {
        if let Err(e) = archive::finalize(
            game,
            &session,
            result.is_ok(),
            if result.is_ok() {
                "game_exited"
            } else {
                "startup_failed"
            },
        ) {
            note(&format!("pending archive {e:#}"))
        }
    }
    note(&format!("SESSION END {result:?}"));
    result
}
fn main() {
    let a: Vec<_> = env::args().collect();
    match run(&a) {
        Ok(code) => std::process::exit(code),
        Err(e) => {
            if !a.iter().any(|x| x == "--check-only") {
                unsafe {
                    MessageBoxW(
                        null_mut(),
                        wide(&format!("{e:#}")).as_ptr(),
                        wide("NexGen 启动失败").as_ptr(),
                        MB_OK | MB_ICONERROR,
                    );
                }
            }
            std::process::exit(2)
        }
    }
}

#[test]
fn nexgen_selector_precedes_engine_ai() {
    let args = game_args();
    assert_eq!(args.matches("-i=NexGen.dll").count(),1);
    assert!(args.contains("-i=NexGen.dll -i=Ares.dll -i=CnCNet-Spawner.dll -i=Phobos.dll -i=libra2yrcpp.dll"));
    assert!(args.ends_with("\"gamemd-spawn.exe\" -SPAWN -LOG -CD -Include -Inheritance"));
}
