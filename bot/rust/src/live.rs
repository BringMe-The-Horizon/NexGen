use super::{brain::*, bridge::*, wire::commands::*};
use anyhow::{ensure, Result};
use prost::Message;
use rayon::prelude::*;
use serde_json::json;
use std::sync::OnceLock;
use std::{
    fs,
    fs::File,
    io::{BufWriter, Write},
    path::Path,
    thread,
    time::{Duration, Instant},
};
// Only a sale with several unprotected disks can generate a second
// decision on a negative receipt. Hold this seat's remaining drain and
// utility commands, without blocking movement or the other houses.
type UtilityId=Option<(u32,i32)>;
type Follow=(Order,UtilityId,Instant);
#[derive(Default)]
pub(crate) struct DrainSales(Vec<(Order,Instant,std::collections::VecDeque<Follow>)>);
impl DrainSales {
    pub(crate) fn defer(&mut self,q:Order,charge:UtilityId,at:Instant)->bool{
        if q.drain.is_none() && !(q.op==9 && q.kind==1){return false}
        let Some((_,_,tail))=self.0.iter_mut().find(|e|e.0.seat==q.seat) else{return false};
        if !tail.iter().any(|(o,c,_)|match (q.drain,o.drain){
            (Some((n,_,_)),Some((m,_,_)))=>o.actor==q.actor&&n==m,
            (None,None)=>charge.is_some()&&charge==*c&&o.heap==q.heap,
            _=>false,
        }){
            tail.push_back((q,charge,at));
        }
        true
    }
    pub(crate) fn submitted(&mut self,q:Order,at:Instant){
        if q.drain.is_some_and(|(_,_,left)|left>1){
            self.0.push((q,at,Default::default()));
        }
    }
    // Call after Brain::ack. A refusal advances to the next pair in
    // the original snapshot even if the settings changed in the meantime.
    pub(crate) fn resume(&mut self,q:Order,b:&mut Brain,mut issue:impl FnMut(&mut Brain,Order,UtilityId,Instant)->bool){
        let Some(i)=self.0.iter().position(|e|e.0.seat==q.seat && e.0.actor==q.actor && e.0.drain==q.drain)else{return};
        let (_,at,mut tail)=self.0.swap_remove(i);
        if let Some(next)=b.take_drain_retry(q){tail.push_front((next,None,at));}
        while let Some((next,id,when))=tail.pop_front(){
            if issue(b,next,id,when) && next.drain.is_some(){
                self.0.push((next,when,tail));
                break
            }
        }
    }
}

pub(crate) fn dispatch_owner(s:&crate::wire::ra2yr::GameState,b:&Brain,q:Order)->Result<()>{
    ensure!(
        q.seat == b.id
            && s.houses
                .iter()
                .any(|h| h.array_index == q.seat && h.self_ == b.ptr && controlled(h)),
        "house mismatch (unowned house {}, assigned {})",q.seat,b.id
    );
    Ok(())
}


// Until placement and expansion finish, the next entry of any seat may
// be a new order. Stop at that boundary rather than promoting another
// house ahead of it. Keep sequence numbers stable for the ordinary tail.
pub(crate) fn publish_starts(s:&crate::wire::ra2yr::GameState,brains:&mut [Brain],
        plans:&[(Plan,u64)],ring:&mut Ring,at:Instant,mut note:impl FnMut(Order)->Result<()>)->Result<Vec<usize>>{
    let n=plans.len();
    let mut done=vec![0;n];
    if n==0 || n!=brains.len() || ring.read(16)!=ring.read(20) || ring.occupied(){return Ok(done)}
    let f=s.current_frame;
    let first=(n-f as usize%n)%n;
    'dispatch: for seq in 0..{
        for off in 0..n{
            let i=(first+off)%n;
            let Some(&q)=plans[i].0.orders.get(seq) else{break 'dispatch};
            let b=&mut brains[i];
            // Paired tasks wait for the original receipt sequence. No
            // cancellation, sale, placement or delivery is advanced.
            if q.op!=1 || q.drain.is_some() || !b.independent_start(q.target){break 'dispatch}
            if q.seat!=b.id || !s.houses.iter().any(|h|h.array_index==q.seat&&h.self_==b.ptr&&controlled(h)){break 'dispatch}
            // If nothing was written leave this order in normal dispatch.
            if !ring.write(q,f,at){break 'dispatch}
            done[i]+=1;
            b.sent(q,f);
            note(q)?;
        }
    }
    Ok(done)
}

pub(crate) fn remaining_starts(orders:Vec<Order>,published:usize)->impl Iterator<Item=(usize,Order)>{
    orders.into_iter().enumerate().skip(published)
}
fn sale_live(s:&crate::wire::ra2yr::GameState,b:&Brain,q:Order)->bool{
    let Some((uid,f,_))=q.drain else{return false};
    s.current_frame>=f && s.houses.iter().any(|h|h.array_index==q.seat&&h.self_==b.ptr&&controlled(h)&&!h.current_player)
        && s.objects.iter().any(|o|o.pointer_self==q.actor&&o.unique_id==uid&&o.object_type==6&&
                o.pointer_house==b.ptr&&o.health>0&&o.on_map&&!o.in_limbo&&!matches!(o.current_mission,18|19))
}

#[test]
fn drain26_live_identity_and_fifo(){
    use crate::wire::ra2yr::{GameState,House,Object};
    let mut b=Brain::new(1,10);
    let h=House{array_index:1,self_:10,faction:"French".into(),..Default::default()};
    let o=Object{object_type:6,pointer_self:12,unique_id:111,pointer_house:10,health:1,on_map:true,..Default::default()};
    let mut s=GameState{houses:vec![h],objects:vec![o],current_frame:100,..Default::default()};
    let sale=Order{seat:1,actor:12,x:111,op:5,drain:Some((111,100,2)),..Default::default()};
    assert!(sale_live(&s,&b,sale));
    for k in 0..11{
        let mut t=s.clone();
        let p=&mut t.objects[0];
        match k{
            0=>p.pointer_self+=1,1=>p.unique_id+=1,2=>p.pointer_house+=1,3=>p.in_limbo=true,
            4=>p.health=0,5=>p.current_mission=18,6=>p.current_mission=19,7=>p.on_map=false,
            8=>t.houses[0].is_human_player=true,9=>t.houses[0].current_player=true,_=>t.current_frame=99,
        }
        assert!(!sale_live(&t,&b,sale));
    }
    let mut batch=DrainSales::default();
    let now=Instant::now();
    batch.submitted(sale,now);
    let next=Order{seat:1,actor:13,x:112,op:5,drain:Some((112,100,1)),..Default::default()};
    let fire=Order{op:9,kind:1,seat:1,heap:8,..Default::default()};
    assert!(!batch.defer(Order{seat:2,..fire},None,now));
    assert!(!batch.defer(Order{op:7,..fire},None,now));
    assert!(!batch.defer(Order{op:1,..fire},None,now));
    assert!(batch.defer(next,None,now));
    assert!(batch.defer(fire,Some((8,1)),now));
    assert!(batch.defer(fire,Some((8,1)),now));
    let mut writes=vec![];
    let mut send=|_:&mut Brain,q:Order,id:UtilityId,t:Instant|{
        assert_eq!(t,now);writes.push((q.op,q.actor,id));true
    };
    batch.resume(Order{seat:2,..sale},&mut b,&mut send);
    batch.resume(sale,&mut b,&mut send);
    assert_eq!(batch.0.len(),1);
    batch.resume(next,&mut b,&mut send);
    assert_eq!(writes,[(5,13,None),(9,0,Some((8,1)))]);
    assert!(batch.0.is_empty());
    s.houses[0].defeated=true;
    assert!(!sale_live(&s,&b,sale));
}

static FREQ: OnceLock<i64> = OnceLock::new();
#[link(name = "kernel32")]
extern "system" {
    fn QueryPerformanceCounter(v: *mut i64) -> i32;
    fn QueryPerformanceFrequency(v: *mut i64) -> i32;
}
pub fn ns() -> u64 {
    unsafe {
        let freq = *FREQ.get_or_init(|| {
            let mut w = 0;
            QueryPerformanceFrequency(&mut w);
            w
        });
        let mut tick = 0;
        QueryPerformanceCounter(&mut tick);
        (tick as u128 * 1_000_000_000 / freq.max(1) as u128) as _
    }
}
struct Native<'a>{
    ws:&'a mut Link,
    trace:&'a mut Option<BufWriter<File>>,
    frame:u32,seat:i32,layout:bool,worker:&'a scan::Worker,
}
impl expansion::Engine for Native<'_>{
    fn place(&mut self,q:PlaceQuery)->Result<PlaceQuery>{
        let ty=q.type_class;
        let input=self.trace.as_ref().map(|_|q.coordinates.iter().map(|p|(p.x/256,p.y/256)).collect::<Vec<_>>());
        let answer=self.ws.call(q)?;
        if let Some(trace)=self.trace.as_mut(){
            writeln!(trace,"{}",json!({"event":if self.layout{"layoutTerrain"}else{"terrain"},"type":ty,"seat":self.seat,"f":self.frame,"input":input,
                "legal":answer.coordinates.iter().map(|p|(p.x/256,p.y/256)).collect::<Vec<_>>() }))?;
        }
        Ok(answer)
    }
    fn terrain_batch(&mut self,requests:Vec<PlaceQuery>)->Result<Vec<PlaceQuery>>{
        let trace_items=self.trace.as_ref().map(|_|requests.iter().map(|q|
            (q.type_class,q.coordinates.iter().map(|p|(p.x/256,p.y/256)).collect::<Vec<_>>())).collect::<Vec<_>>());
        let start=Instant::now();
        let answers=self.ws.placement_checks(requests)?;
        if let (Some(t),Some(items))=(self.trace.as_mut(),trace_items){
            let elapsed=start.elapsed().as_micros();
            for (i,((ty,input),answer))in items.into_iter().zip(&answers).enumerate(){
                writeln!(t,"{}",json!({"event":"layoutTerrain","type":ty,"seat":self.seat,"f":self.frame,"input":input,
                    "part":i,"count":answers.len(),"group_us":elapsed,
                    "legal":answer.coordinates.iter().map(|p|(p.x/256,p.y/256)).collect::<Vec<_>>() }))?;
            }
        }
        Ok(answers)
    }
    fn probe(&mut self,q:ManeuverQuery)->Result<(ManeuverQuery,Option<crate::wire::ra2yr::GameState>)>{
        let count=q.probes.len();
        let goals=self.trace.as_ref().map(|_|q.probes.iter().map(|p|p.goal.map(|c|(c.x,c.y))).collect::<Vec<_>>());
        let answer=self.ws.call(q)?;
        ensure!(answer.version>0&&answer.probes.len()==count,"incomplete travel response");
        if let Some(trace)=self.trace.as_mut(){
            writeln!(trace,"{}",json!({"event":"legs","seat":self.seat,"f":self.frame,"seen":answer.frame,
                "requested":goals,"probes":answer.probes.iter().map(|p|(p.unique_id,p.owner,p.valid,p.reachable,p.waypoint.map(|c|(c.x,c.y)),p.distance_cells)).collect::<Vec<_>>() }))?;
        }
        let latest=if answer.frame>self.frame{Some(self.ws.state()?)}else{None};
        Ok((answer,latest))
    }
    fn trace(&mut self,row:serde_json::Value){if let Some(t)=self.trace.as_mut(){let _=writeln!(t,"{row}");}}
    fn recording(&self)->bool{self.trace.is_some()}
    fn scan(&self)->Option<&scan::Worker>{Some(self.worker)}
    fn pending(&mut self,owner:u32,(ptr,uid,ty):(u32,u32,u32))->Result<Option<(bool,u32)>>{
        let s=match self.ws.state(){
            Ok(state)=>state,
            Err(e)=>{self.trace(json!({"event":"status_error","f":self.frame,"seat":self.seat,"error":e.to_string()}));return Ok(None)}
        };
        let still=crate::brain::layout::completed(&s,owner,(ptr,uid,ty));
        if self.recording(){self.trace(json!({"event":"pending","seat":self.seat,"f":self.frame,"checked":s.current_frame,"product":uid,"pending":still}));}
        Ok(Some((still,s.current_frame)))
    }
}
pub(crate) fn record_receipt(r:&Receipt,f:u32,success:&mut u64,errors:&mut u64,declined_sales:&mut u64,
                  log:&mut File,traces:&mut Option<BufWriter<File>>)->Result<()> {
    let q=r.order;
    if r.status == 1 {
        if !r.accepted(){*declined_sales+=1;}
        *success += 1
    } else {
        *errors += 1;
        if *errors <= 24 {
            writeln!(log, "failed f={f} {:?} rc={}", q, r.code)?;
        }
    }
    if let Some(t) = traces {
        writeln!(
            t,
            "{}",
            json!([
                "a", f, q.seat, q.op, q.kind, q.heap, r.status, r.code, r.frame, r.age,
                q.actor, q.target
            ])
        )?;
    }
    Ok(())
}

// A defeated local observer is different from a recorded local loss.
// A remote human may still be playing when the host is eliminated.
fn terminal(s:&crate::wire::ra2yr::GameState,network:bool,actors:usize)->Option<&'static str>{
    use crate::wire::ra2yr::LoadStage;
    if s.stage==LoadStage::StageExitGame as i32{return Some("exit")}
    if network{return None}
    let h=s.houses.iter().find(|h|h.current_player)?;
    if h.is_winner{return Some("local win")}
    if h.is_loser{return Some("local loss")}
    if h.defeated && h.is_game_over{return Some("local final")}
    if h.defeated && actors<2{return Some("observer with no remaining contest")}
    None
}

fn confirmed_exit(latest:&crate::wire::ra2yr::GameState,session:u64)->bool {
    use crate::wire::ra2yr::LoadStage;
    latest.stage==LoadStage::StageExitGame as i32 &&
        (session==0 || latest.economy_session_id==0 || latest.economy_session_id==session)
}

#[test]
fn end23_failed_query_requires_engine_exit(){
    use crate::wire::ra2yr::{House,GameState,LoadStage};
    let mut s=GameState{stage:LoadStage::StageIngame as i32,economy_session_id:11,..Default::default()};
    s.houses.push(House{current_player:true,defeated:true,is_loser:true,..Default::default()});
    assert!(!confirmed_exit(&s,11));
    s.stage=LoadStage::StageExitGame as i32;
    assert!(!confirmed_exit(&s,12));
    assert!(confirmed_exit(&s,11));
    s.economy_session_id=0;
    assert!(confirmed_exit(&s,11));
    assert!(!anyhow::anyhow!("map::at").is::<crate::bridge::InFlight>());
}

#[test]
fn end23_observation_and_results(){
    use crate::wire::ra2yr::{House,GameState,LoadStage};
    let Some(root)=std::env::var_os("NX_EVIDENCE")else{return};
    let root=Path::new(&root);
    let cases:Vec<([bool;7],bool)>=serde_json::from_slice(&std::fs::read(root.join("end23-cases.json")).unwrap()).unwrap();
    assert_eq!(cases.len(),128);
    for ([current_player,defeated,is_winner,is_loser,is_game_over,exited,remote],end) in cases{
        let mut s=GameState{stage:if exited {LoadStage::StageExitGame}else{LoadStage::StageIngame} as i32,..Default::default()};
        s.houses.push(House{current_player,is_human_player:true,defeated,is_winner,is_loser,is_game_over,..Default::default()});
        assert_eq!(terminal(&s,remote,2).is_some(),end);
    }
    for (name,frame) in [("heck-miner-long",8102),("egypt-parareserve",1),("egypt-paraweak-land",2158)]{
        let dir=root.join("rooms").join(name);
        let read=|n|GameState::decode(&*std::fs::read(dir.join(format!("end23-{n}.pb"))).unwrap()).unwrap();
        let before=read(0);let mut after=read(1);
        assert_eq!(after.current_frame,frame);
        assert_eq!(terminal(&before,false,1),None);
        assert_eq!(terminal(&after,false,1),Some("local loss"));
        assert_eq!(terminal(&after,true,3),None);
        after.houses.iter_mut().find(|h|h.current_player).unwrap().is_loser=false;
        assert_eq!(terminal(&after,false,2),None);
        assert_eq!(terminal(&after,false,1),Some("observer with no remaining contest"));
    }
}
pub fn play(
    game: &Path,
    out: &Path,
    frames: u32,
    seconds: u64,
    log: &mut File,
    panel: Option<&Path>,
) -> Result<()> {
    let testing = frames != 0;
    let start = Instant::now();
    ns();
    let mut ws = loop {
        if let Ok(c) = Link::connect() {
            break c;
        }
        ensure!(
            start.elapsed().as_secs() < 90,
            "interface 14521 unavailable"
        );
        thread::sleep(Duration::from_millis(200));
    };
    writeln!(log, "connected")?;
    let (mut s, mut ring, initial) = loop {
        ensure!(
            start.elapsed().as_secs() < 300,
            "waiting for native state timed out"
        );
        let s = ws.state()?;
        if s.current_frame > 0 && !s.houses.is_empty() {
            match Ring::open() {
                Ok(r) => {
                    let initial = ws.catalog()?;
                    if !initial.object_types.is_empty() {
                        break (s, r, initial);
                    }
                }
                Err(e) => {
                    if s.current_frame % 100 == 1 {
                        writeln!(log, "ring {e}")?
                    }
                }
            }
        }
        thread::sleep(Duration::from_millis(40));
    };
    writeln!(
        log,
        "ready f={} caps={} houses={} objects={} types={} ore={} tech={}",
        s.current_frame,
        ring.read(24),
        s.houses.len(),
        s.objects.len(),
        initial.object_types.len(),
        ring.ore(s.current_frame).len(),
        ring.read(40)
    )?;
    for h in &s.houses {
        writeln!(
            log,
            "{} {} {} human={} local={} ai={} ptr={} mask={}",
            h.array_index,
            h.faction,
            h.type_array_index,
            h.is_human_player,
            h.current_player,
            controlled(h),
            h.self_,
            h.allies_mask
        )?;
    }
    let map = ws.call(NavalMapQuery::default())?;
    writeln!(
        log,
        "map {}x{} {} cells",
        map.width,
        map.height,
        map.cells.len()
    )?;
    if testing {
        fs::write(out.join("initial.pb"), initial.encode_to_vec())?;
        fs::write(out.join("map.pb"), map.encode_to_vec())?;
        fs::write(out.join("start.pb"), s.encode_to_vec())?;
    }
    let mut world = World::new(game, &initial, &map)?;
    let worker=scan::Worker::start(testing.then_some(out))?;
    let terrain=ws.terrain()?;
    if testing {fs::write(out.join("terrain.pb"),terrain.encode_to_vec())?;}
    world.init_terrain(&terrain);
    let mut sites=if testing{Some(BufWriter::new(File::create(out.join("sites.jsonl"))?))}else{None};
    let mut extensions=if testing{Some(BufWriter::new(File::create(out.join("expansion.jsonl"))?))}else{None};
    let mut minerals=MineralSurvey::default();
    let mut rejected_trees=Vec::new();
    let mut trees_at=0;
    let mut tactical_at=0;
    let mut geography=units::Geography::default();
    let mut hazards=if testing{Some(BufWriter::new(File::create(out.join("hazards.bin"))?))}else{None};
    let mut tactical=if testing{Some(BufWriter::new(File::create(out.join("commands.jsonl"))?))}else{None};
    let mut production=if testing{Some(BufWriter::new(File::create(out.join("production.jsonl"))?))}else{None};
    let mut observations=if testing{Some(BufWriter::new(File::create(out.join("observations.jsonl"))?))}else{None};
    // Explicit private test capture. An interrupted gzip game recording can
    // omit the last few hundred frames, including the final combat receipts.
    let mut decision_states=if testing&&out.join("capture-decisions.request").is_file(){
        Some(BufWriter::new(File::create(out.join("decisions.bin"))?))
    }else{None};
    let mut formations=if testing{Some(BufWriter::new(File::create(out.join("groups.jsonl"))?))}else{None};
    let development_session=if s.economy_session_id!=0 {s.economy_session_id} else {
        std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH)?.as_nanos() as u64
    };
    writeln!(log,"development session {development_session}")?;
    let mut brains: Vec<_> = s
        .houses
        .iter()
        .filter(|h| world.playable(h))
        .map(|h| Brain::for_match(h.array_index, h.self_, development_session))
        .collect();
    for line in world.bind_lobby(game,&s){writeln!(log,"{line}")?;}
    let mut funds=crate::panel::Funds::new(&initial);
    let mut topology=Topology::new(map,s.current_frame);
    let mut reports=ArmyReports::new(game,initial,topology.current.clone(),&brains,&world.cfg,testing.then_some(out))?;
    let registered:Vec<_>=brains.iter().map(|b|b.ptr).collect();
    let mut task_readers=TaskReaders::new(&world,registered.iter().copied());
    let actors: Vec<_> = brains.iter().map(|b| b.id).collect();
    writeln!(log, "actors {:?}", actors)?;
    let mut traces = if testing {
        Some(BufWriter::new(File::create(out.join("events.jsonl"))?))
    } else {
        None
    };
    let mut samples = vec![];
    let mut deferred: std::collections::BTreeMap<(usize, u32), (Order, u32, Instant)> =
        Default::default();
    let mut last = None;
    let mut last_sample = None;
    let mut last_log = None;
    let mut snapshot = Instant::now();
    let mut draining=None::<Instant>;
    let session = s.economy_session_id;
    let network=s.houses.iter().any(|h|h.is_human_player&&!h.current_player);
    let expect_result=testing&&out.join("expect-result.request").is_file();
    let mut ending=None;
    let mut declined_sales=0u64;
    let (mut sent, mut success, mut errors, mut pressure) = (0u64, 0u64, 0u64, 0u64);
    let mut feed = crate::special::Feed::open();
    let mut intel = crate::special::Intel::default();
    let mut utility = crate::special::UtilityReceipts::default();
    let mut publication=Publication::default();
    let mut drain_sales=DrainSales::default();
    let mut charges=if testing{Some(BufWriter::new(File::create(out.join("utility-intent.jsonl"))?))}else{None};
    let mut ore = PublishedOre::default();
    let mut ore_capture=if testing&&out.join("capture-ore.request").is_file(){
        Some(BufWriter::new(File::create(out.join("ore23.bin"))?))
    }else{None};
    let store=crate::funds_store::Store::live(testing);
    if store.is_none(){writeln!(log,"CashForecast.v1 unavailable")?;}
    let mut scan_reported=None::<String>;
    loop {
    let mut scan_failed=false;
    let drive=(||->Result<()>{
    loop {
        let f = s.current_frame;
        let mut opening_moves=Vec::new();
        if session==0 || s.economy_session_id==0 || session==s.economy_session_id {
            if let Some(result)=terminal(&s,network,actors.len()){
                ending=Some(result);
                break
            }
        }
        if f == 0 || session != 0 && s.economy_session_id != 0 && s.economy_session_id != session {
            break;
        }
        publication.begin();
        for r in ring.collect() {
            utility.receipt(&r);
            let q = r.order;
            if q.drain.is_some(){record_receipt(&r,f,&mut success,&mut errors,&mut declined_sales,log,&mut traces)?;}
            if let Some(b) = brains.iter_mut().find(|b| b.id == q.seat) {
                if q.op==2{
                    let fresh=ws.state().ok();
                    let proof=fresh.as_ref().filter(|s|s.current_frame>=r.frame);
                    b.placement_feedback(q,f.max(r.frame),r.status==1,proof);
                }
                let partner=b.partner(&world,&r);
                b.ack(f, &r, &world);
                if b.capture_waiting(q.capture){
                    // A blocked or stale sale ends this attempt. Never wait on the native ring.
                    if let Some(now)=ws.state().ok().filter(|t|t.current_frame>=f.max(r.frame)&&t.economy_session_id==s.economy_session_id){
                        let at=now.current_frame;
                        let access=recognition_access(ring.read(8),ring.read(24),[ring.read(28),ring.read(32),ring.read(36),ring.read(40)]);
                        let marks=ring.latest_markers();
                        let mut scene=Snap::new(&intel,&world,&now,&ore.cells,access,ore.minimum,marks.as_ref().map(|v|v.1.clone()).unwrap_or_default());
                        scene.marker_frame=marks.map(|m|m.0);
                        let mut io=Tactics{gate:&mut publication,owner:b.ptr,session:now.economy_session_id,scene:&scene,reads:RecoveryReads::default(),ws:&mut ws,ring:&mut ring,
                            snapshot:Instant::now(),seat:b.id,frame:at,trace:&mut tactical,events:&mut traces,
                            queued:vec![],failed:0,rejected_trees:&mut rejected_trees,previous_stop:false};
                        if let Err(e)=b.resume_capture(q.capture,&scene,&mut io){
                            writeln!(log,"captured building seat={} f={at} {e:#}",b.id)?;
                        }
                        pressure+=io.failed;sent+=io.queued.len()as u64;
                        for other in io.queued{if other.kind!=0x7e{b.sent(other,at);}}
                        if !rejected_trees.is_empty(){
                            world.discard_trees(&rejected_trees);rejected_trees.clear();
                            trees_at=0;tactical_at=0;
                        }
                    }else{b.discard_capture(q.capture);}
                }
                if q.drain.is_some(){
                    let mut resumed=Vec::new();
                    drain_sales.resume(q,b,|b,next,id,at|{
                        if !s.houses.iter().any(|h|h.array_index==next.seat&&h.self_==b.ptr&&controlled(h)&&!h.current_player){return false}
                        if next.drain.is_some() && !sale_live(&s,b,next){return false}
                        if next.op==9 && (id!=crate::special::UtilityReceipts::identity(&intel,&next)||
                            id.and_then(|key|utility.duplicate(&next,key)).is_some()){return false}
                        if !publication.gate(&ring,next,b.ptr,s.economy_session_id,f,||ws.state(),&mut tactical){
                            pressure+=1;return false
                        }
                        if next.drain.is_some() && publication.after.as_ref().is_some_and(|now|!sale_live(now,b,next)){return false}
                        if !ring.write(next,f,at){pressure+=1;return false}
                        if let Some(key)=id{utility.sent(&next,key,f);}
                        b.sent(next,f);
                        sent+=1;
                        if testing{resumed.push((next,id));}
                        true
                    });
                    for (other,charge) in resumed{
                        if other.op==9{
                            if let Some(t)=charges.as_mut(){
                                writeln!(t,"{}",json!([f,other.seat,other.heap,other.x,other.y,intel.frame,charge,Option::<&str>::None]))?;
                            }
                        }
                        if let Some(t)=&mut traces{
                            writeln!(t,"{}",json!(["s",f,other.seat,other.op,other.kind,other.heap,other.flag,other.x,other.y,other.actor,other.target,ns()]))?;
                        }
                    }
                }
                if let Some((other,when))=partner{
                    if s.houses.iter().any(|h|h.array_index==other.seat && h.self_==b.ptr && controlled(h)){
                        if publication.gate(&ring,other,b.ptr,s.economy_session_id,f,||ws.state(),&mut tactical) &&
                            ring.write(other,f,when) {
                            b.sent(other,f);sent+=1;
                            if let Some(t)=&mut traces{
                                writeln!(t,"{}",json!(["s",f,other.seat,other.op,other.kind,other.heap,other.flag,other.x,other.y,other.actor,other.target,ns()]))?;
                            }
                        }else{
                            pressure+=1;b.task_unpublished(&world,other.target);
                        }
                    }else{b.task_unpublished(&world,other.target);}
                }
            }
            if q.drain.is_none(){record_receipt(&r,f,&mut success,&mut errors,&mut declined_sales,log,&mut traces)?;}
        }
        let observed=Instant::now();
        for b in &mut brains{b.expire_orders(&world,observed);}
        if last != Some(f) {
            last = Some(f);
            if let Some(path) = panel {
                if let Err(e) = funds.observe(&s,path,store.as_ref()) {
                    writeln!(log, "funds {e}")?;
                }
            }
            if testing && last_sample.is_none_or(|x| f >= x + 12) {
                let counts: Vec<_> = (0..actors.len() + 1)
                    .map(|id| {
                        s.houses
                            .iter()
                            .find(|h| h.array_index == id as i32)
                            .map(|h| {
                                s.objects
                                    .iter()
                                    .filter(|o| {
                                        o.on_map
                                            && !o.in_limbo
                                            && o.object_type != 6
                                            && o.pointer_house == h.self_
                                    })
                                    .count()
                            })
                            .unwrap_or(0)
                    })
                    .collect();
                samples.push(json!([f, ns(), counts]));
                last_sample = Some(f);
            }
            if last_log.is_none_or(|x| f >= x + 240) {
                writeln!(
                    log,
                    "f={f} ms={} sent={sent} ok={success} error={errors} busy={pressure} {}",
                    start.elapsed().as_millis(),
                    summary(&world, &s)
                )?;
                last_log = Some(f);
                if testing {
                    fs::write(out.join("last.pb"), s.encode_to_vec())?;
                }
            }
            if testing&&f>=frames{
                if !ring.occupied(){break}
                if draining.get_or_insert_with(Instant::now).elapsed()>=Duration::from_secs(3){
                    writeln!(log,"queue pending after final observation f={f} unobserved={}",sent-success-errors)?;
                    break
                }
                // No new plans while a test is collecting its last native receipts.
                s=ws.state()?;continue
            }
            if seconds>0&&start.elapsed().as_secs()>=seconds{break;}
            ore.refresh_live(f,|offset|ring.read(offset));
            if let Some(file)=ore_capture.as_mut(){
                for n in [f,ore.minimum,ore.cells.len() as u32]{file.write_all(&n.to_le_bytes())?;}
                for &(x,y,g) in &ore.cells{
                    let cell=x as u32|((y as u32)<<9)|((g as u32)<<18);
                    file.write_all(&cell.to_le_bytes())?;
                }
            }
            if topology.due(f){
                let started=Instant::now();
                let reply=ws.call(NavalMapQuery::default());
                let query_us=started.elapsed().as_micros();
                let at=reply.as_ref().map_or(0,|r|r.frame);
                match topology.refresh(game,&mut world,f,reply){
                    Ok(changed)=>{
                        if changed{reports.update_map(topology.current.clone());}
                        if testing{
                            writeln!(log,"terrain f={f} native={at} changed={changed} query_us={query_us} total_us={}",started.elapsed().as_micros())?;
                            if changed{fs::write(out.join(format!("map-{f}.pb")),topology.current.encode_to_vec())?;}
                        }
                    }
                    Err(err)=>writeln!(log,"terrain failed f={f} native={at} {err:#}")?,
                }
            }
            // Expansion and placement can run between production turns.
            if minerals.due(f) {
                let started=Instant::now();
                let reply=ws.call(OreMapQuery::default());
                let query_us=started.elapsed().as_micros();
                let at=reply.as_ref().map_or(0,|q|q.frame);
                match minerals.apply(&mut world,f,reply) {
                    Ok(changed) if testing=>{
                        let total_us=started.elapsed().as_micros();
                        let data=minerals.data.as_ref().unwrap();
                        if changed {
                            let bytes=data.encode_to_vec();
                            if !out.join("minerals.pb").exists(){fs::write(out.join("minerals.pb"),&bytes)?;}
                            fs::write(out.join(format!("ore-{f}.pb")),bytes)?;
                        }
                        writeln!(log,"survey f={f} deposits={} native={at} changed={changed} query_us={query_us} total_us={total_us}",data.cells.len())?;
                    }
                    Ok(_)=>{}
                    Err(e)=>writeln!(log,"survey failed f={f} native={at} {e:#}")?,
                }
            }
            let access = recognition_access(ring.read(8),ring.read(24),
                [ring.read(28), ring.read(32), ring.read(36), ring.read(40)]);
            if feed.is_none(){feed=crate::special::Feed::open()}
            if !feed.as_mut().is_some_and(|a|a.refresh(f,&mut intel)){
                intel=Default::default();
            }
            let tasks_due=brains.iter().any(|b|b.task_input_due(&s));
            if let Some(reason)=world.refresh_consumers(game,tasks_due){writeln!(log,"parameters f={f} {reason}")?;}
            if world.refresh_specs(game,intel.pid,&s)||f==1{
                writeln!(log,"specs f={f} matched={} game={}",world.spec_count(),intel.pid)?;
            }
            if !world.ready_ground(){
                if let Ok(data)=ws.terrain(){
                    world.init_terrain(&data);
                    if testing&&world.ready_ground(){fs::write(out.join("terrain.pb"),data.encode_to_vec())?;}
                }
            }
            let maneuver_tick=brains.iter().any(|b|b.maneuvers_due(&s));
            let observe=maneuver_tick||brains.iter().any(|b|b.defense_observation(&s)||b.task_observation(&s,&intel));
            let mut force_read=observe.then(||units::ForceRead::prepare(&s));
            if f>=tactical_at {
                let refresh=f>=trees_at;
                let query=ManeuverQuery{include_trees:refresh,include_radiation:true,..Default::default()};
                let scan=match &mut force_read{
                    Some(read)=>read.scan(&s,&geography,&mut ws,query),
                    None=>ws.call(query),
                }.inspect_err(|_|scan_failed=true)?;
                scan_reported=None;
                if let Some(output)=&mut hazards{
                    let bytes=scan.encode_to_vec();
                    output.write_all(&f.to_le_bytes())?;
                    output.write_all(&u32::from(refresh).to_le_bytes())?;
                    output.write_all(&(bytes.len()as u32).to_le_bytes())?;
                    output.write_all(&bytes)?;
                }
                if refresh{trees_at=f+300;}
                world.radiation(f,scan,refresh);
                tactical_at=f+3;
            }
            world.refresh_fields(&s);
            let markers=ring.latest_markers();
            let stamp=markers.as_ref().map(|r|r.0);
            let mut snap = Snap::new(
                &intel,
                &world,
                &s,
                &ore.cells,
                access,
                ore.minimum,
                markers.map(|r|r.1).unwrap_or_default(),
            );
            snap.marker_frame=stamp;
            if let Some(read)=force_read{
                snap.ammo=ring.flight_ammo(f);
                match snap.observe_forces(&mut geography,&mut ws,testing,read){
                    Ok(Some(row))=>if let Some(t)=&mut formations{writeln!(t,"{row}")?;},
                    Err(e)=>writeln!(log,"troop observation f={f} {e}")?,
                    _=>{}
                }
            }else if brains.iter().any(|b|b.needs_mutant_starts(&intel)||b.task_battle_due(&s)){
                // A policy read between tactical passes needs only the
                // current team election, never a second formation query.
                if let Err(e)=snap.observe_starts(&mut geography,&mut ws){
                    writeln!(log,"starting land f={f} {e}")?;
                }
            }
            task_readers.publish(&mut snap,&brains);
            for b in &mut brains{
                let mut io=Native{worker:&worker,ws:&mut ws,trace:&mut extensions,frame:f,seat:b.id,layout:false};
                if let Err(e)=b.prepare_expansion(&snap,&mut io){writeln!(log,"expansion prepare seat={} f={f} {e}",b.id)?;}
            }
            let clean=snap.combat_objects();
            let reduced=clean.as_ref().map(|s|snap.combat_snapshot(s));
            let combat=reduced.as_ref().unwrap_or(&snap);
            let mut plans: Vec<_> = brains
                .par_iter_mut()
                .map(|b| {
                    let now = ns();
                    let plan = b.plan(&snap,combat,&registered);
                    (plan, ns() - now)
                })
                .collect();
            // A completed tower may require current groups between combat
            // observations. Share a single query on this same snapshot. Keep
            // the tactical view and its deadlines untouched.
            let placement_groups=!observe&&plans.iter().any(|(p,_)|p.placement_groups);
            if let Some(file)=&mut decision_states{
                if observe||placement_groups||brains.iter().any(|b|b.task_tick(f)||b.production_tick(f)){
                    let bytes=s.encode_to_vec();
                    file.write_all(&(bytes.len()as u32).to_le_bytes())?;
                    file.write_all(&bytes)?;
                }
            }
            for b in &brains{
                if let Some(store)=&store{b.publish_funds(store,&s);}
                if let Some(summary)=b.situation_log(&snap){writeln!(log,"{summary}")?;}
                if let Some(t)=&mut production{if let Some(row)=b.production_trace(f){writeln!(t,"{row}")?;}}
                if let Some(t)=&mut observations{if let Some(row)=b.observation(&snap){writeln!(t,"{row}")?;}}
            }
            Brain::plan_teams(&mut brains,combat,&mut plans);
            Brain::finish_tactics(&mut brains,combat,&mut plans,&mut ring,Ring::marker_view,|ring,team,index,plan|{
                let id=team[index].id;
                let mut io=Tactics{gate:&mut publication,owner:team[index].ptr,session:s.economy_session_id,scene:&snap,reads:RecoveryReads::default(),ws:&mut ws,ring,snapshot,seat:id,frame:f,trace:&mut tactical,events:&mut traces,
                    queued:vec![],failed:0,rejected_trees:&mut rejected_trees,previous_stop:false};
                if let Err(e)=Brain::maneuvers(team,index,combat,plan,&mut io,testing){
                    plan.maneuver_error=Some(format!("urgent {id} {f} {e:#}"));
                }
                pressure+=io.failed;sent+=io.queued.len()as u64;
                for q in io.queued{if q.kind!=0x7e{if let Some(b)=team.iter_mut().find(|b|b.id==q.seat){b.sent(q,f);}}}
                Ok(())
            })?;
            let mut extra=None;
            if placement_groups{
                let mut view=snap.combat_snapshot(&s);
                let read=units::ForceRead::prepare(&s);
                match view.observe_forces(&mut geography,&mut ws,testing,read){
                    Ok(Some(row))=>if let Some(t)=&mut formations{writeln!(t,"{row}")?;},
                    Err(e)=>writeln!(log,"placement troop observation f={f} {e}")?,
                    _=>{}
                }
                extra=Some(view);
            }
            let published=publish_starts(&s,&mut brains,&plans,&mut ring,snapshot,|q|{
                sent+=1;
                if let Some(t)=&mut traces{
                    writeln!(t,"{}",json!(["s",f,q.seat,q.op,q.kind,q.heap,q.flag,q.x,q.y,q.actor,q.target,ns()]))?;
                }
                Ok(())
            })?;
            let mut work = vec![];
            for (index, (mut plan, elapsed)) in plans.into_iter().enumerate() {
                let id = brains[index].id;
                // A captured structure may be sold directly by a task. Settle
                // that admission before enumerating adjacent foundations.
                let mut io=Tactics{gate:&mut publication,owner:brains[index].ptr,session:s.economy_session_id,scene:&snap,reads:RecoveryReads::default(),ws:&mut ws,ring:&mut ring,snapshot,seat:id,frame:f,trace:&mut tactical,events:&mut traces,
                    queued:vec![],failed:0,rejected_trees:&mut rejected_trees,previous_stop:false};
                if let Err(e)=brains[index].react(&snap,&mut io,testing){writeln!(log,"emergency seat={id} f={f} {e:#}")?;}
                io.expire_carriers(&brains[index]);
                let mut native=Native{worker:&worker,ws:&mut *io.ws,trace:&mut extensions,frame:f,seat:id,layout:true};
                if let Err(e)=brains[index].building_orders(extra.as_ref().unwrap_or(&snap),&mut plan,&io.queued,&mut native){writeln!(log,"placement seat={id} f={f} {e}")?;}
                native.layout=false;
                if let Err(e)=brains[index].run_expansion(&snap,&mut plan,&mut native){writeln!(log,"expansion run seat={id} f={f} {e}")?;}
                if let Some(t) = io.events.as_mut() {
                    writeln!(
                        t,
                        "{}",
                        json!([
                            "p",
                            f,
                            id,
                            elapsed,
                            plan.orders.len(),
                            snapshot.elapsed().as_micros()
                        ])
                    )?;
                }
                if let Some(e)=&plan.schedule_error{writeln!(log,"unit schedule seat={id} f={f} {e}")?;}
                if plan.unit_setting_error{writeln!(log,"unit production seat={id} f={f} invalid SpecialTasks Settings.Enabled")?;}
                if let Some(e)=plan.maneuver_error.take(){writeln!(log,"maneuver planning seat={id} f={f} {e}")?;}
                brains[index].aim_cannons(&snap,|q|io.write(q,"GTGCAN:idle bearing"));
                if let Err(e)=Brain::maneuvers(&mut brains,index,combat,&mut plan,&mut io,testing){writeln!(log,"maneuver execution seat={id} f={f} {e}")?;}
                if let Some(row)=brains[index].take_maneuver_report(){
                    writeln!(log,"立回 h{id} f{f} 角色={} 编队={} 入队失败={}",row["roles"],row["squads"],io.failed)?;
                    writeln!(log,"立回动作 f{f} {}",row["actions"])?;
                    if row["contacts"].as_array().is_some_and(|a|!a.is_empty()){
                        writeln!(log,"接敌依据 f{f} {}",row["contacts"])?;
                    }
                }
                pressure+=io.failed;sent+=io.queued.len()as u64;
                for q in io.queued{if q.kind!=0x7e{if let Some(b)=brains.iter_mut().find(|b|b.id==q.seat){b.sent(q,f);}}}
                for ptr in plan.cancel_moves {deferred.remove(&(index,ptr));}
                for group in plan.legs.chunks(48){
                    let probes:Vec<_>=group.iter().flat_map(|x|x.probes.iter().cloned()).collect();
                    let count=probes.len();
                    ensure!(count<=256,"native probe limit");
                    let response=ws.call(ManeuverQuery{probes,..Default::default()})?;
                    ensure!(response.probes.len()==count && response.version>0,"incomplete egress probes");
                    let mut start=0;
                    for (seq,leg) in group.iter().enumerate(){
                        let end=start+leg.probes.len();
                        let q=leg.order;
                        if let Some(pt)=response.probes[start..end].iter().find_map(|a|
                            if a.valid && a.unit==q.actor && a.unique_id==q.heap && a.reachable {a.waypoint}else{None})
                        {
                            work.push((2,seq,index,q.pos(pt.x,pt.y)));
                        }
                        start=end;
                    }
                }
                if let Some(query)=plan.survey {
                    let result=(||->Result<_>{
                        let answer=ws.call(query.placement())?;
                        ensure!(answer.terrain_only && answer.type_class==query.yard && answer.house_class==query.house,"unacknowledged building query");
                        let legal=query.goals(&answer);
                        let mut reachable=Vec::new();
                        if !legal.is_empty(){
                            let probes=ws.call(query.probes(&legal))?;
                            ensure!(probes.version>0 && probes.probes.len()==legal.len(),"incomplete MCV reachability");
                            reachable=query.reachable(&legal,&probes);
                        }
                        if let Some(t)=&mut sites{
                            writeln!(t,"{}",json!({"f":f,"id":id,"uid":query.uid,
                              "batch":query.batch.iter().map(|p|p.0).collect::<Vec<_>>(),
                              "legal":legal.iter().map(|p|p.0).collect::<Vec<_>>(),
                              "reachable":reachable}))?;
                        }
                        Ok(reachable.first().copied())
                    })();
                    if let Err(e)=&result {writeln!(log,"settlement f={f} seat={id} {e}")?;}
                    brains[index].survey_answer(&query,result,f);
                }
                for (seq, q) in remaining_starts(plan.orders,published[index]) {
                    if snap.berserk_actor(q){continue}
                    work.push((if q.op == 7 { 2 } else { 0 }, seq, index, q));
                }
            }
            let mut queue = vec![];
            for (class, seq, index, q) in work {
                if q.op == 7 {
                    let key = (index, q.actor);
                    if let Some((previous, old, then)) = deferred.get_mut(&key) {
                        if previous.kind != q.kind
                            || previous.target != q.target
                            || previous.flag != q.flag
                            || previous.heap != q.heap
                        {
                            *old = f;
                            *then = snapshot
                        }
                        *previous = q;
                    } else {
                        deferred.insert(key, (q, f, snapshot));
                    }
                } else {
                    queue.push((class, f, seq, index, q, snapshot));
                }
            }
            deferred.retain(|&(i, _), &mut (q, at, _)| {
                let house = &brains[i];
                house.keep_deferred(&snap,q,at)
            });
            for (&(i, _), &(q, at, then)) in &deferred {
                let urgency = if matches!(q.kind, 1 | 120 | 118 | 7) || f - at >= 16 {
                    2
                } else {
                    3
                };
                let prev = brains[i].last.get(&q.actor).map_or(0, |x| x.1 as usize);
                queue.push((urgency, at, prev, i, q, then));
            }
            queue.sort_by_key(|(class, at, seq, index, _, _)| {
                (*class, *at, *seq, (*index + f as usize) % brains.len())
            });
            // A completed product can leave the factory during a terrain or path query.
            // One fresh snapshot suffices for all houses in this dispatch.
            let latest=if queue.iter().any(|x|matches!(x.4.op,2|4|8)||x.4.drain.is_some()){Some(ws.state()?)}else{None};
            for (_, _, _, i, q, start_time) in queue {
                let b = &mut brains[i];
                dispatch_owner(&s,b,q)?;
                if q.drain.is_some() && !latest.as_ref().is_some_and(|s|s.current_frame>=f&&sale_live(s,b,q)){continue}
                if q.op==2 && !latest.as_ref().is_some_and(|s|s.current_frame>=f && b.confirm_placement(s,q.target)){continue}
                if q.op==4 && !latest.as_ref().is_some_and(|s|s.current_frame>=f && b.confirm_product(s,q.target)){continue}
                if q.op==1&&b.task_deferred(q.target){b.hold_partner(q,start_time);continue}
                let charge=crate::special::UtilityReceipts::identity(&intel,&q);
                if !drain_sales.0.is_empty()&&drain_sales.defer(q,charge,start_time){continue}
                let duplicate=charge.and_then(|id|utility.duplicate(&q,id));
                if q.op==9 && q.kind==1{
                    if let Some(t)=charges.as_mut(){
                        writeln!(t,"{}",json!([f,q.seat,q.heap,q.x,q.y,intel.frame,charge,duplicate]))?;
                    }
                    if duplicate.is_some(){continue}
                }
                let ready=publication.gate(&ring,q,b.ptr,s.economy_session_id,f,||ws.state(),&mut tactical);
                let current=publication.newest(latest.as_ref());
                if q.drain.is_some() && !current.is_some_and(|s|s.current_frame>=f&&sale_live(s,b,q)){continue}
                if q.op==2 && !current.is_some_and(|s|s.current_frame>=f && b.confirm_placement(s,q.target)){continue}
                if q.op==4 && !current.is_some_and(|s|s.current_frame>=f && b.confirm_product(s,q.target)){continue}
                if q.op==8&&(!current.is_some_and(|fresh|
                        ring.can_cancel_product(q,b.ptr,s.economy_session_id,f,fresh))
                    || (ready && !b.cancel_attempt(q,f,ring.read(8)==1))){continue}
                if ready && ring.write(q, f, start_time) {
                    drain_sales.submitted(q,start_time);
                    if let Some(id)=charge{utility.sent(&q,id,f);}
                    if q.op == 7 {
                        deferred.remove(&(i, q.actor));
                    }
                    b.sent(q, f);
                    if b.is_opening_trip(q){opening_moves.push((i,s.economy_session_id));}
                    sent += 1;
                    if let Some(t) = &mut traces {
                        writeln!(
                            t,
                            "{}",
                            json!([
                                "s",
                                f,
                                q.seat,
                                q.op,
                                q.kind,
                                q.heap,
                                q.flag,
                                q.x,
                                q.y,
                                q.actor,
                                q.target,
                                ns()
                            ])
                        )?;
                    }
                } else {
                    pressure += 1;
                    if q.op==1{b.task_unpublished(&world,q.target);}
                    if q.op == 7 {
                        break;
                    }
                }
            }
            // Start background reporting only after tactical and queued
            // deliveries. Keep the same observation and its original frame.
            if observe{reports.publish(Some(&snap),log)?;}
            // No later planning pass may reuse a tree rejected by the engine.
            if !rejected_trees.is_empty(){
                world.discard_trees(&rejected_trees);rejected_trees.clear();
                trees_at=0;tactical_at=0;
            }
            if ws.2.active(){
                for b in &brains{if b.task_tick(f){ws.2.finish(b.id,f);}}
            }
            world.contacts(&s);
        } else {
            thread::sleep(Duration::from_millis(3))
        }
        s = ws.state()?;
        snapshot = Instant::now();
        // Initial travel uses the first state after publishing a move.
        // This read is shared by all houses and is independent of ring receipts.
        for (i,session) in opening_moves{brains[i].opening_clock(f,session,&s);}
    }
    Ok(())
    })();
    if let Err(e)=drive{
        // A game can exit while a path request is already in flight. A command
        // error alone is never a result. Require a fresh, same-session exit flag.
        if !e.is::<crate::bridge::InFlight>(){return Err(e)}
        let Ok(last)=ws.state() else{return Err(e)};
        // The read-only hazard scan precedes this frame's plans. Its reply has
        // already been consumed. Replan from a fresh snapshot, never from stale
        // radiation or tree data, and never retry an order or a transport error.
        if scan_failed && session!=0 && last.economy_session_id==session &&
            last.current_frame>=s.current_frame && last.stage==crate::wire::ra2yr::LoadStage::StageIngame as i32 {
            let reason=format!("{e:#}");
            if scan_reported.as_ref()!=Some(&reason){
                writeln!(log,"hazard scan failed f={} retry on fresh state {} {reason}",s.current_frame,last.current_frame)?;
                scan_reported=Some(reason);
            }
            s=last;snapshot=Instant::now();
            continue
        }
        if !confirmed_exit(&last,session){return Err(e)}
        let result="exit";
        writeln!(log,"query at shutdown f={} state={} {e:#}",s.current_frame,last.current_frame)?;
        ending=Some(result);s=last;
    }
    break
    }
    if let Some(result)=ending{
        // Read only completed receipts from this session once. No partner orders,
        // retries, queries or waiting after a terminal state.
        let f=s.current_frame;
        let final_receipts=ring.collect();
        if !final_receipts.is_empty(){
            writeln!(log,"final receipts f={f} observed={}",final_receipts.len())?;
        }
        for r in final_receipts{
            record_receipt(&r,f,&mut success,&mut errors,&mut declined_sales,log,&mut traces)?;
        }
        writeln!(log,"result f={} {result} unobserved={}",s.current_frame,sent.saturating_sub(success+errors))?;
    }
    reports.publish(None,log)?;
    if testing {
        if let Some(result)=ending{
            fs::write(out.join("result.pb"),s.encode_to_vec())?;
            fs::write(out.join("result.json"),json!({"result":result,"frame":s.current_frame,"stage":s.stage,
                "target":frames,"target_met":s.current_frame>=frames,"expected":expect_result,"network":network,
                "pending":sent.saturating_sub(success+errors)}).to_string())?;
        }
        if expect_result{
            ensure!(matches!(ending,Some("local win"|"local loss"|"local final"|"exit")),"result not reached");
        }else{
            ensure!(s.current_frame >= frames, "short run");
        }
        fs::write(out.join("last.pb"), s.encode_to_vec())?;
        fs::write(out.join("frames.json"), serde_json::to_vec(&samples)?)?;
        fs::write(out.join("decisions.json"),json!({"actors":actors,"final":s.current_frame,"outcome":ending,"target_met":s.current_frame>=frames,"ok":success,"accepted":success-declined_sales,"declined_sales":declined_sales,"sent":sent,"error":errors,"busy":pressure}).to_string())?;
    }
    writeln!(
        log,
        "finished f={} sent={sent} ok={success} errors={errors} accepted={} declined_sales={declined_sales}",
        s.current_frame,success-declined_sales
    )?;
    Ok(())
}

struct Tactics<'a>{
    gate:&'a mut Publication,owner:u32,session:u64,
    scene:&'a Snap<'a>,reads:RecoveryReads,
    ws:&'a mut Link,ring:&'a mut Ring,snapshot:Instant,seat:i32,frame:u32,
    trace:&'a mut Option<BufWriter<File>>,events:&'a mut Option<BufWriter<File>>,
    queued:Vec<Order>,failed:u64,rejected_trees:&'a mut Vec<(u32,u32)>,previous_stop:bool,
}
impl Tactics<'_>{
    fn expire_carriers(&mut self,b:&Brain){
        if self.ws.2.carriers.is_empty(){return}
        let mut list=std::mem::take(&mut self.ws.2.carriers);
        list.retain(|&q|{
            if q.seat!=self.seat{return true}
            if self.frame==q.x as u32{return true}
            if b.keeps_chrono_guard(self.scene,q){return true}
            !self.write(Order{kind:4,..q},"end chrono carrier")
        });
        self.ws.2.carriers=list;
    }
    fn log(&mut self,row:serde_json::Value){
        if let Some(t)=&mut self.trace{let _=writeln!(t,"{}",json!([self.frame,self.seat,ns(),row]));}
    }
    fn response(&mut self,q:&ManeuverQuery,r:&ManeuverQuery){
        if self.trace.is_none(){return}
        self.log(json!({"observed":r.frame,"probes":q.probes.iter().zip(&r.probes).map(|(p,a)|(
            p.unit,p.unique_id,p.target,p.target_id,p.goal.map(|g|(g.x,g.y)),p.stop_cells,p.max_cells,
            a.valid,a.reachable,a.search_exhausted,a.waypoint.map(|g|(g.x,g.y)),a.distance_cells,a.can_attack,a.in_range,a.can_crush
        )).collect::<Vec<_>>(),"initial":r.initial_recovery.len()}));
    }
}
impl TacticalIO for Tactics<'_>{
    fn stop_actor_gone(&self,q:Order)->bool{
        self.previous_stop && q.seat==self.seat && self.ring.stop_actor_gone(q,self.frame,self.snapshot)
    }
    fn chrono_snapshot(&mut self)->Result<Option<crate::wire::ra2yr::GameState>>{
        self.ws.state().map(Some)
    }
    fn watch_chrono(&mut self,u:&crate::wire::ra2yr::Object,sent:u32,dest:(i32,i32)){
        self.ws.2.watch(self.seat,u,sent,dest);
        if self.ring.read(24)&CHRONO_GUARD_CAP!=0 {
            if let Some(q)=self.scene.chrono_guard(self.seat,u,sent,dest){
                if self.write(q,"chrono carrier"){
                    self.ws.2.carriers.push(q);
                }
            }
        }
    }
    fn chrono_arrived(&self,u:&crate::wire::ra2yr::Object,sent:u32,dest:(i32,i32))->bool{
        self.ws.2.arrived(self.seat,u,sent,dest,self.frame)
    }
    // A shared director can dispatch for a different allied house.
    // Publication checks must follow the same validated view as its orders.
    fn seat(&mut self,id:i32,owner:u32){self.seat=id;self.owner=owner;}
    fn read_ready(&self,slot:usize)->bool{self.reads.ready(slot)}
    fn start_read(&mut self,slot:usize,q:&ManeuverQuery)->Result<Option<ManeuverQuery>>{
        self.reads.submit(self.ws,slot,q.clone())?;
        if self.trace.is_some(){
            self.log(json!({"recovery_submit":slot,"request":self.reads.pending_id(slot),
                "actors":q.probes.iter().map(|p|(p.unit,p.unique_id)).collect::<Vec<_>>()}));
        }
        Ok(None)
    }
    fn take_read(&mut self,slot:usize,q:&ManeuverQuery)->Result<ManeuverQuery>{
        let request=self.trace.is_some().then(||self.reads.pending_id(slot));
        let reply=self.reads.receive(self.ws,slot);
        if let Some(key)=request{
            self.log(json!({"recovery_receive":slot,"request":key,"released":self.reads.pending_id(slot).is_none(),
                "actors":reply.as_ref().ok().map(|r|r.probes.iter().map(|p|(p.unit,p.unique_id)).collect::<Vec<_>>())}));
        }
        let r=reply?;self.response(q,&r);Ok(r)
    }
    fn refreshed(&mut self,observed:u32)->Result<Option<crate::wire::ra2yr::GameState>>{
        if observed<=self.frame{return Ok(None)}
        let s=self.ws.state()?;
        if self.trace.is_some(){self.log(json!({"task_recheck":s.current_frame,"observed":observed}));}
        Ok(Some(s))
    }
    fn query(&mut self,q:ManeuverQuery)->Result<ManeuverQuery>{
        if self.trace.is_none(){return self.ws.call(q)}
        let r=self.ws.call(q.clone())?;self.response(&q,&r);Ok(r)
    }
    fn pair(&mut self,a:ManeuverQuery,b:ManeuverQuery)->Result<(ManeuverQuery,ManeuverQuery)>{
        if self.trace.is_none(){return self.ws.pair(a,b)}
        let (r,t)=self.ws.pair(a.clone(),b.clone())?;self.response(&a,&r);self.response(&b,&t);Ok((r,t))
    }
    fn write(&mut self,q:Order,reason:&str)->bool{
        if self.scene.berserk_actor(q){
            if self.trace.is_some(){self.log(json!({"berserk":q.heap,"reason":reason}));}
            return false
        }
        let stopping=matches!(reason,"cancel unsafe task move"|"cancel unsafe iron move");
        if stopping && self.previous_stop && q.seat==self.seat && self.ring.stop_pending(q,self.frame,self.snapshot){
            if self.trace.is_some(){
                self.log(json!({"pending_stop":[q.actor,q.heap,q.kind,q.x,q.y,q.z,q.target,q.flag],"reason":reason}));
            }
            return true;
        }
        let accepted=q.seat==self.seat &&
            self.gate.gate(self.ring,q,self.owner,self.session,self.frame,||self.reads.state(self.ws),self.trace) &&
            self.ring.write(q,self.frame,self.snapshot);
        self.previous_stop=stopping&&accepted;
        if accepted{
            self.queued.push(q);
            if let Some(t)=&mut self.events{let _=writeln!(t,"{}",json!(["s",self.frame,q.seat,q.op,q.kind,q.heap,q.flag,q.x,q.y,q.actor,q.target,ns()]));}
        }else{self.failed+=1;}
        if self.trace.is_some(){self.log(json!({"write":[q.actor,q.heap,q.kind,q.x,q.y,q.z,q.target,q.flag],"reason":reason,"ok":accepted}));}
        accepted
    }
    fn hold_marker(&self)->bool{self.ring.read(24)&(1<<5)!=0}
    fn ore_escape(&self)->bool{self.ring.read(24)&ORE_ESCAPE_CAP!=0}
    fn signals(&self)->Option<Vec<crate::bridge::Marker>>{self.ring.latest_markers().map(|r|r.1)}
    fn observe(&mut self,row:serde_json::Value){self.log(row);}
    fn stale_tree(&mut self,key:(u32,u32)){self.rejected_trees.push(key);}
    fn reject(&mut self,u:&crate::wire::ra2yr::Object,reason:&str,cause:&str,goal:Option<(i32,i32)>){
        if self.trace.is_some(){self.log(json!({"unit":u.unique_id,"reason":reason,"rejected":cause,"goal":goal}));}
    }
}

// Recognition and cross-faction technology have independent capabilities.
// Until the live header is ready, recognition falls back to normal visibility
// and the previous match cannot grant technology to this seat.
fn recognition_access(ready:u32, capabilities:u32, mut access:[u32;4])->[u32;4] {
    let caps=if ready==1 {capabilities} else {0};
    const SEATS:u32=(1<<24)-1;
    if caps & (1<<3)==0 {
        access[..3].fill(u32::MAX);
    } else {
        for mask in &mut access[..3] {*mask &= SEATS;}
    }
    access[3]=if caps & (1<<9)!=0 {access[3]&SEATS} else {0};
    access
}

#[test]
fn visibility24_header() {
    assert_eq!(recognition_access(1,1<<9,[0,0,0,12]),[!0,!0,!0,12]);
    let access=recognition_access(1,8|(1<<9),[2,4,2,12]);
    let rights=|seat|[0usize,1,2].map(|i|access[i]&(1u32<<seat)!=0);
    assert_eq!(rights(1u32),[true,false,true]);
    assert_eq!(rights(2u32),[false,true,false]);
    assert_eq!(access[3],12);
}

#[test]
fn technology_requires_a_ready_advertised_mask() {
    let words=[2,4,2,12];
    for ready in [0,2,u32::MAX] {
        assert_eq!(recognition_access(ready,520,words),[!0,!0,!0,0]);
    }
    assert_eq!(recognition_access(1,0,words),[!0,!0,!0,0]);
    assert_eq!(recognition_access(1,8,words),[2,4,2,0]);
    assert_eq!(recognition_access(1,520,[0xff80_0001;4]),[0x80_0001;4]);
    for (ready,caps,expected) in [(1,520,12),(0,520,0),(1,8,0),(1,512,12),(1,0,0)] {
        assert_eq!(recognition_access(ready,caps,words)[3],expected);
    }
}

// One wait budget per coordinator pass. Reuse the post-drain snapshot for
// the remaining seats rather than reviving authority from an older snapshot.
#[derive(Default)]
struct Publication {
    limit:Capacity,
    after:Option<Box<crate::wire::ra2yr::GameState>>,
    failed:bool,
}
impl Publication{
    fn begin(&mut self){
        self.limit.begin();
        self.after=None;
        self.failed=false;
    }
    fn permits(&self,seat:i32,owner:u32,session:u64,frame:u32)->bool{
        !self.failed && self.after.as_ref().is_none_or(|s|s.current_frame>=frame &&
            s.economy_session_id==session && s.houses.iter().any(|h|
                h.array_index==seat && h.self_==owner && controlled(h)))
    }
    fn gate(&mut self,ring:&Ring,q:Order,owner:u32,session:u64,frame:u32,
            state:impl FnOnce()->Result<crate::wire::ra2yr::GameState>,
            trace:&mut Option<BufWriter<File>>)->bool{
        if self.failed{return false}
        let Some((head,tail,wait,free))=self.limit.space(ring,||thread::sleep(Duration::from_millis(1)))else{
            return self.permits(q.seat,owner,session,frame)
        };
        if free{
            match state(){
                Ok(s) if s.economy_session_id==session && s.current_frame>=frame &&
                        self.after.as_ref().is_none_or(|p|p.current_frame<=s.current_frame)=>{
                    self.after=Some(Box::new(s));
                }
                _=>self.failed=true
            }
        }
        let allow=free && self.permits(q.seat,owner,session,frame);
        if let Some(t)=trace{
            let _=writeln!(t,"{}",json!([frame,q.seat,ns(),{"wait_space":[head,tail,ring.read(20)],
                "us":wait.as_micros() as u64,"open":free,"checked":self.after.as_ref().map(|s|s.current_frame),
                "allowed":allow,"order":[q.op,q.kind,q.actor,q.heap,q.x,q.y,q.z,q.target,q.flag]}]));
        }
        allow
    }
    fn newest<'s>(&'s self,first:Option<&'s crate::wire::ra2yr::GameState>)->Option<&'s crate::wire::ra2yr::GameState>{
        match (first,self.after.as_deref()){
            (Some(a),Some(b)) if a.current_frame>b.current_frame=>Some(a),
            (_,Some(b))=>Some(b),
            _=>first
        }
    }
}

#[cfg(test)]
#[test]
fn publication_rechecks_authority_after_drain(){
    use crate::wire::ra2yr::{GameState,House};
    let now=GameState{current_frame:210,economy_session_id:525,houses:vec![
        House{array_index:1,self_:333,faction:"British".into(),..Default::default()},
        House{array_index:2,self_:444,faction:"French".into(),..Default::default()}],..Default::default()};
    let stale=GameState{current_frame:204,..Default::default()};
    let mut gate=Publication::default();
    assert!(gate.permits(1,333,525,201));
    gate.after=Some(Box::new(now.clone()));
    assert!(gate.permits(1,333,525,202));
    assert!(gate.permits(2,444,525,210));
    assert_eq!(gate.newest(Some(&stale)).unwrap().current_frame,210);
    assert_eq!(gate.newest(None).unwrap().current_frame,210);
    assert!(!gate.permits(1,444,525,202));
    assert!(!gate.permits(1,333,526,202));
    assert!(!gate.permits(1,333,525,211));
    assert!(!gate.permits(3,333,525,202));
    for n in 0..5{
        let mut s=now.clone();
        let h=&mut s.houses[0];
        match n{0=>h.defeated=true,1=>h.current_player=true,2=>h.is_human_player=true,
            3=>h.is_game_over=true,_=>h.is_loser=true}
        gate.after=Some(Box::new(s));
        assert!(!gate.permits(1,333,525,202));
        assert!(gate.permits(2,444,525,202));
    }
    gate.failed=true;
    assert!(!gate.permits(2,444,525,202));
    gate.begin();
    assert!(gate.permits(2,444,525,202));
    assert_eq!(gate.newest(Some(&stale)).unwrap().current_frame,204);
}
