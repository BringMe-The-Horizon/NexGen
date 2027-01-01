use super::{wire::commands as cmd, wire::ra2yr::*, wire::*};
use anyhow::{anyhow, ensure, Context, Result};
use prost::{Message, Name};
use std::{
    ffi::c_void,
    net::TcpStream,
    sync::atomic::{AtomicU32, AtomicU8, Ordering::*},
    time::{Duration, Instant},
};
use tungstenite::{Message as Ws, WebSocket};

type Socket = WebSocket<TcpStream>;
pub struct Link(Socket, Socket, pub(crate) ChronoArrivals);
// Follow only the vehicles just sent by a task. Reuse snapshots already read
// by Link::state. No extra request, general movement history or order here.
#[derive(Default)]
pub(crate) struct ChronoArrivals{
    session:u64, latest:u32, pending:Vec<ChronoTrip>, pub(crate) carriers:Vec<Order>,
}
struct ChronoTrip{
    seat:i32, owner:u32, ptr:u32, uid:u32, sent:u32, dest:(i32,i32), arrived:Option<u32>,
}
impl ChronoTrip{
    fn matches(&self,seat:i32,u:&Object,sent:u32,dest:(i32,i32))->bool{
        (self.seat,self.owner,self.ptr,self.uid,self.sent,self.dest)==
        (seat,u.pointer_house,u.pointer_self,u.unique_id,sent,dest)
    }
}
impl ChronoArrivals{
    pub(crate) fn active(&self)->bool{!self.pending.is_empty()}
    fn vehicle(u:&Object)->bool{
        u.object_type==1&&u.health>0&&u.on_map&&!u.in_limbo&&u.transporter==0&&!u.mind_controlled&&
        u.pointer_self!=0&&u.unique_id!=0&&u.pointer_house!=0
    }
    pub(crate) fn watch(&mut self,seat:i32,u:&Object,sent:u32,dest:(i32,i32)){
        if self.session==0||sent>self.latest||!Self::vehicle(u){return}
        self.pending.retain(|q|q.seat!=seat||q.ptr!=u.pointer_self||q.matches(seat,u,sent,dest));
        if self.pending.iter().any(|q|q.matches(seat,u,sent,dest)){return}
        self.pending.push(ChronoTrip{seat,owner:u.pointer_house,ptr:u.pointer_self,uid:u.unique_id,sent,dest,arrived:None});
    }
    pub(crate) fn observe(&mut self,s:&GameState){
        let f=s.current_frame;
        if self.session!=s.economy_session_id||f<self.latest{
            self.pending.clear();self.carriers.clear();
            self.session=s.economy_session_id;
        }
        self.latest=f;
        if self.pending.is_empty(){return}
        self.pending.retain_mut(|q|{
            if f<=q.sent{return true}
            if !s.houses.iter().any(|h|h.self_==q.owner&&h.array_index==q.seat&&!h.defeated){return false}
            let Some(u)=s.objects.iter().find(|o|o.pointer_self==q.ptr)else{return q.arrived.is_none()&&f-q.sent<150};
            if u.unique_id!=q.uid||u.pointer_house!=q.owner||u.health<=0||u.mind_controlled||u.object_type!=1{return false}
            if q.arrived.is_none()&&f-q.sent<=150&&Self::vehicle(u)&&u.coordinates.is_some_and(|p|
                (f64::from(p.x)-f64::from(q.dest.0)).hypot(f64::from(p.y)-f64::from(q.dest.1))<=5.*256.){
                q.arrived=Some(f);
            }
            q.arrived.is_some()||f-q.sent<150
        });
    }
    pub(crate) fn arrived(&self,seat:i32,u:&Object,sent:u32,dest:(i32,i32),frame:u32)->bool{
        Self::vehicle(u)&&self.pending.iter().any(|q|q.matches(seat,u,sent,dest)&&q.arrived.is_some_and(|at|at<=frame))
    }
    pub(crate) fn finish(&mut self,seat:i32,frame:u32){
        self.pending.retain(|q|q.seat!=seat||frame.saturating_sub(q.sent)<150);
    }
}

#[cfg(test)]
#[test]
fn chrono_observation_is_bound_to_one_trip(){
    let mut obs=ChronoArrivals::default();
    let mut s=GameState{economy_session_id:1,current_frame:100,..Default::default()};
    let mut u=Object{object_type:1,pointer_house:7,pointer_self:81,unique_id:44,on_map:true,health:200,..Default::default()};
    let dest=(8192,4096);
    let set=|u:&mut Object,x:i32,y:i32|{
        let p=u.coordinates.get_or_insert_with(Default::default);p.x=x;p.y=y;
    };
    set(&mut u,4096,4096);
    s.houses.push(House{self_:7,array_index:2,..Default::default()});
    let mut second=u.clone();second.pointer_self+=1;second.unique_id+=1;
    s.objects=vec![u.clone(),second.clone()];
    obs.observe(&s);obs.watch(2,&u,100,dest);obs.watch(2,&second,100,dest);
    set(&mut s.objects[0],8192,4096);obs.observe(&s);
    assert!(!obs.arrived(2,&u,100,dest,100));
    s.current_frame=101;set(&mut s.objects[0],8192+768,4096+1025);obs.observe(&s);
    assert!(!obs.arrived(2,&u,100,dest,101));
    s.current_frame=102;set(&mut s.objects[0],8192+768,4096+1024);obs.observe(&s);
    s.current_frame=259;set(&mut s.objects[0],4096,4096);obs.observe(&s);
    assert!(obs.arrived(2,&u,100,dest,259));
    for (seat,when,goal,now)in [(1,100,dest,259),(2,99,dest,259),(2,100,(8192,4097),259),(2,100,dest,101)]{
        assert!(!obs.arrived(seat,&u,when,goal,now));
    }
    assert!(!obs.arrived(2,&second,100,dest,259));
    obs.finish(1,259);assert!(obs.arrived(2,&u,100,dest,259));
    obs.finish(2,259);assert!(obs.pending.is_empty());
    for change in 0..14{
        s.current_frame=300;s.economy_session_id=1;s.objects[0]=u.clone();s.houses[0].defeated=false;
        obs.observe(&s);obs.watch(2,&u,300,dest);
        s.current_frame=301;set(&mut s.objects[0],8192,4096);
        match change{
            0=>s.current_frame=299,1=>s.economy_session_id+=1,2=>s.houses[0].defeated=true,
            3=>s.objects[0].unique_id+=1,4=>s.objects[0].pointer_house+=1,5=>s.objects[0].pointer_self+=4,
            6=>s.objects[0].coordinates=None,7=>s.objects[0].on_map=false,8=>s.objects[0].in_limbo=true,
            9=>s.objects[0].transporter=4,10=>s.objects[0].mind_controlled=true,11=>s.objects[0].health=0,
            12=>s.current_frame=451,_=>s.objects[0].object_type=15,
        }
        obs.observe(&s);assert!(!obs.arrived(2,&u,300,dest,452),"{change}");
        obs.finish(2,452);
    }
}



// A native reply failed while the session might be closing. Errors in
// local validation, files or decisions must never count as an engine exit.
#[derive(Debug)]
pub(crate) struct InFlight;
impl std::fmt::Display for InFlight {
    fn fmt(&self,f:&mut std::fmt::Formatter<'_>)->std::fmt::Result {
        f.write_str("native query failed in flight")
    }
}

// Two asynchronous path reads in the current priority portion only. A single
// poll can deliver either or both. Keep the other reply by queue and command ID.
#[derive(Default)]
pub(crate) struct RecoveryReads([Option<(RunCommandAck,Option<CommandResult>)>;2]);
impl RecoveryReads{
    pub(crate) fn pending_id(&self,slot:usize)->Option<(i64,i64)>{
        self.0[slot].as_ref().map(|(key,_)|(key.queue_id,key.id))
    }
    pub fn ready(&self,slot:usize)->bool{self.0[slot].as_ref().is_some_and(|e|e.1.is_some())}
    pub fn submit(&mut self,ws:&mut Link,slot:usize,q:cmd::ManeuverQuery)->Result<()>{
        ensure!(self.0[slot].is_none(),"occupied fallback read slot");
        let key=send(&mut ws.0,2,q)?;self.0[slot]=Some((key,None));Ok(())
    }
    pub fn receive(&mut self,ws:&mut Link,slot:usize)->Result<cmd::ManeuverQuery>{
        let result=self.read_slot(ws,slot);
        // A failed poll has no decodable reply to take. Retire only the
        // requested key. The other slot may already have its own reply.
        self.0[slot]=None;
        result
    }
    fn read_slot(&mut self,ws:&mut Link,slot:usize)->Result<cmd::ManeuverQuery>{
        loop{
            let (key,reply)=self.0[slot].as_ref().context("empty fallback read slot")?;
            if reply.is_some(){
                let r=self.0[slot].take().unwrap().1.unwrap();
                ensure!(r.result_code==0,"fallback failed {} {}",r.result_code,r.error_message);
                return Ok(cmd::ManeuverQuery::decode(&*r.result.context("missing fallback command result")?.value)?)
            }
            let queue=key.queue_id;
            let args=Some(poll_results::Args{queue_id:queue as u64,timeout:3000});
            let p:PollResults=send(&mut ws.1,5,PollResults{args,result:None})?;
            for r in p.result.context("missing fallback result queue")?.results{
                if let Some((_,response))=self.0.iter_mut().flatten().find(|(k,_)|k.queue_id==queue&&k.id==r.command_id){
                    *response=Some(r);
                }
            }
        }
    }
}
fn open() -> Result<Socket> {
    let tcp = TcpStream::connect_timeout(&"127.0.0.1:14521".parse()?, Duration::from_millis(400))?;
    tcp.set_nodelay(true)?;
    tcp.set_read_timeout(Some(Duration::from_secs(60)))?;
    tcp.set_write_timeout(Some(Duration::from_secs(5)))?;
    Ok(tungstenite::client("ws://127.0.0.1:14521/", tcp)?.0)
}
fn send<M: Name, T: Message + Default>(sock: &mut Socket, ty: i32, msg: M) -> Result<T> {
    let command = Some(prost_types::Any {
        type_url: format!("type.googleapis.com/{}", M::full_name()),
        value: msg.encode_to_vec(),
    });
    sock.send(Ws::binary(
        Command {
            command_type: ty,
            command,
            ..Default::default()
        }
        .encode_to_vec(),
    ))?;
    loop {
        match sock.read()? {
            Ws::Binary(bytes) => {
                let r = Response::decode(bytes)?;
                ensure!(r.code == 0, "bridge error {} {:?}", r.code, r.body);
                return Ok(T::decode(&*r.body.context("empty response")?.value)?);
            }
            Ws::Close(_) => return Err(anyhow!("game closed")),
            _ => {}
        }
    }
}
pub(crate) fn placement_window(
    requests:Vec<cmd::PlaceQuery>,
    mut submit:impl FnMut(cmd::PlaceQuery)->Result<RunCommandAck>,
    mut poll:impl FnMut(PollResults)->Result<PollResults>,
)->Result<Vec<cmd::PlaceQuery>>{
    ensure!(requests.iter().all(|q|q.terrain_only),"placement checks must be read-only");
    let mut replies=Vec::with_capacity(requests.len());
    let mut iter=requests.into_iter();
    while iter.len()>0{
        let mut ids=Vec::with_capacity(8);
        for request in iter.by_ref().take(8){
            let ack=submit(request)?;
            ensure!(!ids.iter().any(|k:&RunCommandAck|k.queue_id==ack.queue_id&&k.id==ack.id),"duplicate placement command ID");
            ids.push(ack);
        }
        let mut results:Vec<Option<CommandResult>>=(0..ids.len()).map(|_|None).collect();
        while let Some(n)=results.iter().position(Option::is_none){
            let queue=ids[n].queue_id;
            let args=Some(poll_results::Args{queue_id:queue as u64,timeout:3000});
            let p=poll(PollResults{args,result:None})?;
            for r in p.result.context("missing placement result queue")?.results{
                if let Some(i)=ids.iter().position(|id|id.queue_id==queue&&id.id==r.command_id){
                    ensure!(results[i].is_none(),"duplicate placement result");
                    results[i]=Some(r);
                }
            }
        }
        for r in results.into_iter().flatten(){
            if r.result_code!=0{return Err(anyhow!("placement query failed {} {}",r.result_code,r.error_message).context(InFlight))}
            let result=r.result.context("missing placement result")?;
            ensure!(result.type_url.rsplit_once('/').is_some_and(|(_,n)|n==cmd::PlaceQuery::full_name()),
                "unexpected placement result type");
            replies.push(cmd::PlaceQuery::decode(&*result.value)?);
        }
    }
    Ok(replies)
}

impl Link {
    pub fn connect() -> Result<Self> {
        Ok(Self(open()?, open()?, ChronoArrivals::default()))
    }
    pub fn call<M: Name + Default>(&mut self, m: M) -> Result<M> {
        self.read_reply(m, None)?.context("unexpected command deadline")
    }
    fn read_reply<M: Name + Default>(&mut self, m: M, wait: Option<Duration>) -> Result<Option<M>> {
        let a: RunCommandAck = send(&mut self.0, 2, m)?;
        // Only state observations have a result deadline. Start it after ACK.
        // Finish each poll exchange before issuing another request. I/O errors
        // propagate directly, so an unread reply cannot become the next ACK.
        let deadline=wait.map(|d| Instant::now()+d);
        let mut backoff_ms=1;
        loop {
            let timeout=if let Some(end)=deadline {
                let left=end.saturating_duration_since(Instant::now());
                if left.is_zero(){return Ok(None)}
                left.as_millis().clamp(1,3000) as u64
            }else{3000};
            let args = Some(poll_results::Args {
                queue_id: a.queue_id as u64,
                timeout,
            });
            let started=deadline.map(|_|Instant::now());
            let p: PollResults = send(&mut self.1, 5, PollResults { args, result: None })?;
            let replies=p.result.context("missing result queue")?.results;
            if let (Some(started),Some(end))=(started,deadline) {
                if Instant::now()>=end{return Ok(None)}
                // Some servers complete a blocking poll immediately without
                // a result. Only pace those empty state polls. A real reply
                // never waits, and a blocking poll counts toward the interval.
                if replies.is_empty(){
                    let delay=Duration::from_millis(backoff_ms).saturating_sub(started.elapsed())
                        .min(end.saturating_duration_since(Instant::now()));
                    if !delay.is_zero(){std::thread::sleep(delay)}
                    backoff_ms=(2*backoff_ms).min(4);
                    continue
                }
                backoff_ms=1;
            }
            for r in replies {
                if r.command_id != a.id {
                    continue;
                }
                if r.result_code != 0 {
                    return Err(anyhow!("{} failed {} {}",M::full_name(),r.result_code,r.error_message).context(InFlight));
                }
                let body=r.result.context("empty command result")?;
                if wait.is_some(){
                    ensure!(body.type_url.rsplit_once('/').is_some_and(|(_,name)|name==M::full_name()),
                        "failed to unpack state: {}",body.type_url);
                    return Ok(Some(M::decode(&*body.value).context("failed to unpack state")?));
                }
                return Ok(Some(M::decode(&*body.value)?));
            }
        }
    }
    /// Enqueue at most two independent observations. A poll may return both results.
    pub fn pair<M:Name+Default>(&mut self,a:M,b:M)->Result<(M,M)>{
        let left:RunCommandAck=send(&mut self.0,2,a)?;
        let right:RunCommandAck=send(&mut self.0,2,b)?;
        let mut responses=[None,None];
        while let Some(slot)=responses.iter().position(Option::is_none){
            let queue=if slot==0{left.queue_id}else{right.queue_id};
            let args=Some(poll_results::Args{queue_id:queue as u64,timeout:3000});
            let p:PollResults=send(&mut self.1,5,PollResults{args,result:None})?;
            for r in p.result.context("missing paired result queue")?.results{
                let Some(n)=[&left,&right].iter().position(|key|key.queue_id==queue&&key.id==r.command_id)else{continue};
                if r.result_code!=0{return Err(anyhow!("{} failed {} {}",M::full_name(),r.result_code,r.error_message).context(InFlight))}
                responses[n]=Some(M::decode(&*r.result.context("missing paired command result")?.value)?);
            }
        }
        let [a,b]=responses;Ok((a.unwrap(),b.unwrap()))
    }
    /// Independent, read-only probes for one candidate building chain.
    /// Send in the original order, drain each command ID before returning.
    pub fn placement_checks(&mut self,requests:Vec<cmd::PlaceQuery>)->Result<Vec<cmd::PlaceQuery>>{
        placement_window(requests,|q|send(&mut self.0,2,q),|p|send(&mut self.1,5,p))
    }
    pub fn state(&mut self) -> Result<GameState> {
        let s=loop {
            if let Some(reply)=self.read_reply(cmd::GetGameState::default(),Some(Duration::from_secs(5)))? {
                break reply.state.context("state")?;
            }
            let _=std::io::Write::write_all(&mut std::io::stderr(),b"state result timed out, fetching a fresh snapshot\n");
        };
        // An invalid object catalog reference must not replace the last
        // complete publication or alter arrival tracking.
        ensure!(!s.objects.iter().any(|o|o.pointer_technotypeclass==0),
            "zero TC, frame={}",s.current_frame);
        self.2.observe(&s);
        Ok(s)
    }
    pub fn terrain(&mut self)->Result<MapData>{
        let data=StorageValue{map_data:Some(MapData::default()),..Default::default()};
        self.call(cmd::ReadValue{data:Some(data)})?.data.and_then(|x|x.map_data).context("full map")
    }
    pub fn catalog(&mut self) -> Result<GameState> {
        let mut data = StorageValue::default();
        data.initial_game_state = Some(GameState::default());
        self.call(cmd::ReadValue { data: Some(data) })?
            .data
            .and_then(|x| x.initial_game_state)
            .context("types")
    }
}
type Handle = *mut c_void;
#[link(name = "kernel32")]
extern "system" {
    fn OpenFileMappingW(access: u32, inherit: i32, name: *const u16) -> Handle;
    fn MapViewOfFile(h: Handle, access: u32, hi: u32, lo: u32, n: usize) -> *mut u8;
    fn CloseHandle(h: Handle) -> i32;
    fn UnmapViewOfFile(addr: *mut u8) -> i32;
    fn CreateMutexW(sa: Handle, own: i32, name: *const u16) -> Handle;
    fn GetLastError() -> u32;
}
const SIZE: usize = 8472 + 16 + 4 * 512 * 512;
#[derive(Clone, Copy, Default, Debug)]
pub struct Order {
    pub op: u8,
    pub seat: i32,
    pub kind: i32,
    pub heap: u32,
    pub flag: u32,
    pub x: i32,
    pub y: i32,
    pub z: i32,
    pub actor: u32,
    pub target: u32,
    // Local receipt metadata, kept out of the native command payload.
    pub drain: Option<(u32,u32,usize)>,
    pub capture: u32,
}
impl Order {
    pub fn factory(h: i32, t: &ObjectTypeClass, op: u8) -> Self {
        Self {
            op,
            seat: h,
            kind: t.r#type,
            heap: t.array_index as u32,
            flag: t.naval as u32,
            target: t.pointer_self,
            ..Default::default()
        }
    }
    // The engine's deploy event is a toggle. Specify a stance for infantry
    // so a step completed between planning and execution cannot reverse it.
    // Operation zero retains the vehicle and construction yard command.
    pub fn posture(h: i32, o: &Object, deployed: bool) -> Self {
        let kind = if o.object_type != 15 { 0 } else if deployed { 1 } else { 2 };
        Self { op: 3, seat: h, kind, actor: o.pointer_self, heap: o.unique_id, ..Default::default() }
    }
    pub fn unit(h: i32, o: &Object, mission: i32) -> Self {
        Self {
            op: 7,
            seat: h,
            kind: mission,
            heap: o.unique_id,
            actor: o.pointer_self,
            ..Default::default()
        }
    }
    pub fn aim(mut self, t: &Object) -> Self {
        self.target = t.pointer_self;
        self.flag = t.unique_id;
        self
    }
    pub fn pos(mut self, x: i32, y: i32) -> Self {
        self.x = x;
        self.y = y;
        self
    }
    fn payload(self) -> [u32; 10] {
        [
            self.seat as _,
            self.kind as _,
            self.heap,
            self.flag,
            self.x as _,
            self.y as _,
            self.z as _,
            self.actor,
            0,
            self.target,
        ]
    }
}
/// The native handler must check the source yard UID, physical overlap,
/// destination clearance and a private route before accepting this move.
pub const YARD_EXIT:i32=0x45584954;
// A protected Move with no target can carry a per-escape token in the
// existing argument word. The end message is never an engine mission.
pub const CHRONO_GUARD_CAP:u32=1<<13;
pub const ORE_ESCAPE_CAP:u32=1<<12;
pub const ORE_ESCAPE_TAG:u32=0x4000_0000;
pub const ORE_ESCAPE_END:i32=0x7f;
pub struct Receipt {
    pub order: Order,
    pub status: u8,
    pub code: i32,
    pub frame: u32,
    pub age: f64,
}
impl Receipt {
    // Guarded sale replies may acknowledge processing but explicitly
    // decline the operation. Keep both raw fields for diagnostics.
    pub(crate) fn accepted(&self)->bool{
        self.status==1 && (self.order.op!=5 || self.code==0)
    }
}
pub(crate) type Marker=(i32,u32,i32,i32,u32);

pub(crate) type FlightAmmo=(u32,u32,u32,i32);
fn flight_publication(frame:u32,read:impl Fn(usize)->u32)->Vec<FlightAmmo>{
    const START:usize=4032;
    if read(8)!=1||read(24)&(1<<7)==0{return vec![]}
    for _ in 0..3{
        let seq=read(START);
        if seq==0||seq&1!=0{continue}
        let stamp=read(START+4);
        let count=read(START+8)as usize;
        if count>256||frame.abs_diff(stamp)>90{continue}
        let entries=(0..count).map(|i|{
            let pos=START+12+16*i;
            (read(pos),read(pos+4),read(pos+8),read(pos+12)as i32)
        }).collect();
        std::sync::atomic::fence(Acquire);
        if read(START)==seq{return entries}
    }
    vec![]
}
const MARKER_START:usize=8140;
// A scoped, read-only view of the sequence, header and sixteen markers.
// Workers can read the latest publication without access to the writer.
pub(crate) struct MarkerView<'a>([&'a AtomicU32;83]);
impl<'a> MarkerView<'a>{
    pub(crate) fn new(word:impl Fn(usize)->&'a AtomicU32)->Self{Self(std::array::from_fn(word))}
    pub(crate) fn rows(&self)->Option<Vec<Marker>>{
        marker_publication(|n|self.0[(n-MARKER_START)/4].load(Acquire)).map(|r|r.1)
    }
}
fn marker_publication(read:impl Fn(usize)->u32)->Option<(u32,Vec<Marker>)>{
    const START:usize=MARKER_START;
    for _ in 0..3{
        let seq=read(START);
        if seq==0||seq&1!=0{continue}
        let stamp=read(START+4);
        let count=read(START+8)as usize;
        if count>16{continue}
        let rows=(0..count).map(|i|{
            let o=START+12+i*20;
            (read(o)as i32,read(o+4),read(o+8)as i32,read(o+12)as i32,read(o+16))
        }).collect();
        if read(START)==seq{return Some((stamp,rows))}
    }
    None
}

// The minimum count, list of occupied ore cells and publication frame
// belong to the same seqlock record. Reuse an unchanged, fresh record.
#[derive(Default)]
pub struct PublishedOre{
    sequence:u32,
    pub minimum:u32,
    pub cells:Vec<(i32,i32,bool)>,
}
impl PublishedOre{
    fn clear(&mut self){
        self.sequence=0;self.minimum=0;self.cells.clear();
    }
    pub fn refresh_live(&mut self,frame:u32,read:impl Fn(usize)->u32){
        if read(8)!=1||read(24)&(1<<10)==0{self.clear();return}
        self.refresh(frame,read);
    }
    pub fn refresh(&mut self,frame:u32,read:impl Fn(usize)->u32){
        const OFF:usize=8472;
        for _ in 0..3{
            let seq=read(OFF);
            if seq==0||seq&1!=0{continue}
            let observed=read(OFF+4);
            let count=read(OFF+8)as usize;
            let minimum=read(OFF+12);
            if count>512*512||!(1..=64).contains(&minimum){continue}
            // A well-formed but expired snapshot ends this read. Only a
            // bad or changing publication can be retried in the same call.
            if frame.saturating_sub(observed)>30{break}
            if seq!=self.sequence||self.cells.len()!=count{
                self.sequence=0;
                self.cells.clear();
                self.cells.extend((0..count).map(|i|{
                    let word=read(OFF+16+i*4);
                    ((word&511)as i32,((word>>9)&511)as i32,word&(1<<18)!=0)
                }));
            }
            std::sync::atomic::fence(Acquire);
            if read(OFF)==seq{self.sequence=seq;self.minimum=minimum;return}
        }
        self.clear();
    }
}
#[cfg(test)]
#[test]
fn sale23_ore_revision(){
    let mut ore=PublishedOre::default();
    let load=|dst:&mut PublishedOre,frame,seq,min,amount|dst.refresh(frame,|k|match k-8472{
        0=>seq,4=>200,8=>amount,12=>min,16=>22+9*512+(1<<18),_=>panic!()});
    load(&mut ore,230,2,1,1);assert_eq!(ore.cells,[(22,9,true)]);
    load(&mut ore,231,2,1,1);assert!(ore.cells.is_empty());
    for (seq,min,n)in [(0,1,1),(1,1,1),(2,0,1),(2,65,1),(2,1,512*512+1)]{
        load(&mut ore,201,seq,min,n);assert!(ore.cells.is_empty());
    }
    load(&mut ore,202,4,64,1);assert_eq!(ore.minimum,64);
    let count=std::cell::Cell::new(0);
    ore.refresh(203,|n|match n-8472{
        0=>{count.set(count.get()+2);count.get()},4=>200,8=>1,12=>1,16=>1,_=>panic!()});
    assert_eq!(ore.minimum,0);assert!(ore.cells.is_empty());
}


#[cfg(test)]
#[test]
fn ore_publication_expiry_ends_one_read(){
    use std::cell::Cell;
    let mut ore=PublishedOre::default();
    let live=|i|match i{8=>1,24=>1024,8472=>6,8476=>220,8480=>1,8484=>5,8488=>17,_=>panic!()};
    for (header,reads,words) in [
        ([2,219,1,3],1,0),([3,220,1,3],3,1),([2,220,1,3],4,2),
        ([0,219,1,3],3,1),([2,219,1,0],3,1),([2,219,1,65],3,1),
        ([2,219,262145,1],3,1),
    ]{
        ore.refresh_live(250,live);
        assert_eq!((ore.sequence,ore.minimum,ore.cells.as_slice()),(6,5,&[(17,0,false)][..]));
        let n=Cell::new(0);let data=Cell::new(0);
        ore.refresh_live(250,|k|{
            if k<8472{return live(k)}
            if k==8472{n.set(n.get()+1);}
            if k==8488{data.set(data.get()+1);return if n.get()==1{44}else{999}}
            let current=if n.get()==1{header}else{[4,220,1,3]};
            current[(k-8472)/4]
        });
        assert_eq!((n.get(),data.get()),(reads,words));
        if words==0{assert!(ore.sequence==0&&ore.minimum==0&&ore.cells.is_empty());}
        else{assert_eq!((ore.sequence,ore.minimum,ore.cells.as_slice()),(4,3,&[(487,1,false)][..]));}
    }
    for (ready,bits) in [(0,1024),(2,1024),(1,0),(1,1023)]{
        ore.refresh_live(250,live);
        ore.refresh_live(250,|k|match k{8=>ready,24=>bits,_=>panic!("unpublished buffer")});
        assert!(ore.sequence==0&&ore.minimum==0&&ore.cells.is_empty());
    }
    ore.refresh_live(250,|k|if k==8480{0}else{live(k)});
    assert!(ore.sequence==6&&ore.minimum==5&&ore.cells.is_empty());
    ore.refresh_live(250,live);
    assert_eq!(ore.cells,[(17,0,false)]);
}

pub struct Ring {
    ptr: *mut u8,
    lock: Handle,
    pending: [Option<(Order, u32, Instant)>; 62],
    completed:Vec<Receipt>,
}
fn wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain(Some(0)).collect()
}
impl Drop for Ring {
    fn drop(&mut self) {
        unsafe {
            UnmapViewOfFile(self.ptr);
            CloseHandle(self.lock);
        }
    }
}

// A v1 header can announce one service before the rest. Read the live ready
// word first. Inspecting ownership alone must never authorize command writes.
#[derive(Clone,Copy,Debug,Default)]
pub(crate) struct NativeServices {
    ready:bool,
    mask:u32,
}
impl NativeServices {
    pub(crate) fn read(reader:impl Fn(usize)->Option<u32>)->Self{
        let ready=reader(8)==Some(1);
        Self{ready,mask:if ready {reader(24).unwrap_or(0)} else {0}}
    }
    pub(crate) fn miners(self)->bool{self.ready && self.mask&1!=0}
    pub(crate) fn repairs(self)->bool{self.ready && self.mask&2!=0}
    fn required(self)->bool{self.miners() && self.repairs() && self.mask&1024!=0}
}
fn supported_header(read:impl Fn(usize)->u32)->bool{
    read(0)==u32::from_le_bytes(*b"NX01") && read(4)==1
        && NativeServices::read(|offset|Some(read(offset))).required()
}

impl Ring {
    pub fn open() -> Result<Self> {
        unsafe {
            let h = OpenFileMappingW(6, 0, wide("NexGenCommands").as_ptr());
            ensure!(!h.is_null(), "NexGenCommands missing");
            let ptr = MapViewOfFile(h, 6, 0, 0, SIZE);
            CloseHandle(h);
            ensure!(!ptr.is_null(), "NexGen command map wrong size");
            let lock = CreateMutexW(
                std::ptr::null_mut(),
                0,
                wide("Local\\NexGenMP.rust.writer").as_ptr(),
            );
            let duplicate = GetLastError() == 183;
            let cur = Self {
                ptr,
                lock,
                pending: [None; 62],
                completed:Vec::new(),
            };
            ensure!(!lock.is_null() && !duplicate, "writer already active");
            ensure!(
                supported_header(|offset|cur.read(offset)),
                "native API v1, miners, repairs and mineral snapshot required"
            );
            Ok(cur)
        }
    }
    // Only the coordinator owns this mapping. Native code publishes aligned counters after payload.
    fn word(&self, n: usize) -> &AtomicU32 {
        assert!(n % 4 == 0 && n <= SIZE - 4);
        unsafe { &*self.ptr.add(n).cast() }
    }
    fn byte(&self, n: usize) -> &AtomicU8 {
        assert!(n < SIZE);
        unsafe { &*self.ptr.add(n).cast() }
    }
    pub fn read(&self, n: usize) -> u32 {
        self.word(n).load(Acquire)
    }
    pub fn flight_ammo(&self,frame:u32)->Vec<FlightAmmo>{flight_publication(frame,|offset|self.read(offset))}
    pub(crate) fn marker_view(&self)->Option<MarkerView<'_>>{
        (self.read(24)&(1<<8)!=0).then(||MarkerView::new(|i|self.word(MARKER_START+4*i)))
    }
    pub fn latest_markers(&self)->Option<(u32,Vec<Marker>)>{
        if self.read(24)&(1<<8)==0{return None}
        marker_publication(|offset|self.read(offset))
    }
    pub fn ore(&self,frame:u32)->Vec<(i32,i32,bool)>{
        let mut value=PublishedOre::default();
        value.refresh_live(frame,|offset|self.read(offset));
        value.cells
    }
    // Recovery can revisit the same factory before the previous trip through
    // the command ring has been collected. Assignment of the released slot to
    // another order must not lose an accepted but uncollected receipt.
    pub fn can_cancel_product(&self,q:Order,owner:u32,session:u64,frame:u32,s:&GameState)->bool{
        if q.op!=8||q.actor==0||q.target==0||s.current_frame<frame||s.economy_session_id!=session{return false}
        let same=|old:Order|old.op==8&&old.payload()==q.payload();
        if self.pending.iter().enumerate().any(|(i,slot)|slot.is_some_and(|(old,_,_)|
                same(old)&&self.byte(65+i*64).load(Acquire)!=2))||
            self.completed.iter().any(|r|r.status==1&&same(r.order)){return false}
        s.houses.iter().any(|h|h.array_index==q.seat&&h.self_==owner&&!h.defeated)
            &&s.factories.iter().any(|f|f.owner==owner&&f.object==q.actor)
            &&s.objects.iter().any(|o|o.pointer_self==q.actor&&o.pointer_house==owner&&
                o.unique_id==q.x as u32&&o.pointer_technotypeclass==q.target)
    }
    /// An escape search can try several directions while an identical
    /// request to stop the previous unsafe leg is still the last unread item.
    /// Never reuse a completion, a different snapshot or another actor's slot.
    pub fn stop_pending(&self,q:Order,frame:u32,start:Instant)->bool{
        if q.op!=7 || !matches!(q.kind,0x77|0x79) || q.actor==0 || q.heap==0 ||
            q.drain.is_some() || q.target!=0 || self.read(8)!=1 {return false}
        let wp=self.read(16);
        if !(1..=62).contains(&wp.wrapping_sub(self.read(20))){return false}
        let index=wp.wrapping_sub(1) as usize%62;
        let Some((last,published,stamp))=self.pending[index] else{return false};
        let slot=64+index*64;
        published==frame && stamp==start && last.op==q.op && last.drain.is_none() &&
            last.payload()==q.payload() && self.byte(slot).load(Acquire)==q.op &&
            self.byte(slot+1).load(Acquire)==0
    }
    /// Observe the native result without reaping it. An invalid route is
    /// not enough: only a completed mission rejection for a missing source
    /// makes a further escape attempt on this snapshot obsolete.
    pub fn stop_actor_gone(&self, q:Order, frame:u32, start:Instant)->bool {
        if q.op!=7 || !matches!(q.kind,0x77|0x79) || q.actor==0 || q.heap==0 ||
            q.drain.is_some() || q.target!=0 || self.read(8)!=1 {return false}
        let wp=self.read(16);
        if self.read(20)!=wp {return false}
        let index=wp.wrapping_sub(1) as usize%62;
        let Some((last,published,stamp))=self.pending[index] else{return false};
        // The probe has no destination or escape token. Bind to the
        // preceding cancellation by session turn, owner and both IDs.
        let slot=64+index*64;
        published==frame && stamp==start && last.op==q.op && last.kind==q.kind &&
            last.seat==q.seat && last.actor==q.actor && last.heap==q.heap &&
            last.drain.is_none() && last.target==0 && last.z==0 &&
            self.byte(slot).load(Acquire)==q.op && self.byte(slot+1).load(Acquire)==2 &&
            self.read(slot+36) as i32 == -8
    }

    pub fn write(&mut self, q: Order, frame: u32, start: Instant) -> bool {
        // Retired formation pacing must stay disabled even on an older reader.
        if q.op==7 && q.kind==0x7c {return false}
        if self.read(8) != 1 || !(1..24).contains(&q.seat) {
            return false;
        }
        if q.op==9 && matches!(q.kind,3|4) && (self.read(24)&CHRONO_GUARD_CAP==0 ||
            q.actor==0 || q.target==0 || q.heap==0 || q.z==0 || q.x<0 || q.x as u32>frame || q.y<0){return false}
        if q.op==7 && q.kind==ORE_ESCAPE_END &&
           (self.read(24)&ORE_ESCAPE_CAP==0 || q.actor==0 || q.heap==0 || q.target!=0 ||
            q.flag>>30!=1 || (q.x,q.y,q.z)!=(0,0,0)){return false}
        if q.op==7 && q.kind==0x77 && q.z==YARD_EXIT &&
           (q.flag==0 || q.heap==0 || q.actor==0 || q.target!=0 || self.read(24)&(1<<11)==0){return false}
        let wp = self.read(16);
        let i = wp as usize % 62;
        if wp.wrapping_sub(self.read(20))>=62{return false}
        // A whole army can wrap the ring between two snapshots. Save the old
        // receipt before reusing its physical slot, even for wait-free moves.
        if self.pending[i].is_some(){self.reap();}
        if self.pending[i].is_some() {
            return false;
        }
        let s = 64 + i * 64;
        self.word(s).store(0, Relaxed);
        for (i, v) in q.payload().iter().enumerate() {
            self.word(s + 4 + i * 4).store(*v, Relaxed)
        }
        self.pending[i] = Some((q, frame, start));
        self.byte(s).store(q.op, Release);
        self.word(16).store(wp.wrapping_add(1), Release);
        true
    }
    pub fn occupied(&self)->bool{!self.completed.is_empty()||self.pending.iter().any(Option::is_some)}
    pub fn collect(&mut self)->Vec<Receipt>{
        self.reap();
        std::mem::take(&mut self.completed)
    }
    fn reap(&mut self) {
        for i in 0..62 {
            if let Some((order, frame, start)) = self.pending[i] {
                let off = 64 + i * 64;
                let status = self.byte(off + 1).load(Acquire);
                if status != 0 {
                    self.completed.push(Receipt {
                        order,
                        status,
                        code: self.read(off + 36) as i32,
                        frame,
                        age: start.elapsed().as_secs_f64() * 1000.,
                    });
                    self.pending[i] = None
                }
            }
        }
    }
}

#[cfg(test)]
#[test]
fn live_ring_wrap_keeps_uncollected_results(){
    let mut bytes=vec![0u32;SIZE/4];
    let mut ring=std::mem::ManuallyDrop::new(Ring{
        ptr:bytes.as_mut_ptr().cast(),lock:std::ptr::null_mut(),pending:[None;62],completed:Vec::new()
    });
    ring.word(8).store(1,Release);
    let write=|ring:&mut Ring,k:u32|ring.write(Order{seat:1,op:7,kind:119,heap:k,actor:k+100,..Default::default()},k,Instant::now());
    for i in 0..62{assert!(write(&mut ring,i));}
    assert!(!write(&mut ring,62));
    ring.word(20).store(1,Release);
    assert!(!write(&mut ring,62));
    ring.word(64+36).store((-12i32)as u32,Relaxed);ring.byte(65).store(2,Release);
    assert!(write(&mut ring,62));
    assert!(ring.occupied());assert!(!write(&mut ring,63));
    let got=ring.collect();assert_eq!(got.len(),1);assert_eq!((got[0].frame,got[0].code,got[0].status),(0,-12,2));
    for i in 0..62{ring.byte(65+i*64).store(1,Release);}
    let mut got=ring.collect();got.sort_by_key(|r|r.frame);
    assert!(got.iter().map(|r|r.order.heap).eq(1..=62));assert!(!ring.occupied());assert!(ring.collect().is_empty());
}

#[test]
fn coordination_published_flag_requires_two_stable_reads(){
    let row=(1,4,39,52,1068000);
    for (seq,frame,n,valid)in [(1,20,1,false),(2,20,17,false),(0,20,1,false),(4,200,1,true),(6,20,1,true),(8,20,0,true)]{
        let data=[seq,frame,n,1,4,39,52,1068000];
        let sample=marker_publication(|i|data[(i-8140)/4]);
        assert_eq!(sample,valid.then(||(frame,if n==1{vec![row]}else{vec![]})));
        assert_eq!(sample.filter(|(s,_)|s.abs_diff(20)<=90).map(|(_,v)|v).unwrap_or_default(),if seq==6{vec![row]}else{vec![]});
    }
    let changes=std::cell::Cell::new(0);
    let observed=marker_publication(|i|match i{
        8140=>{changes.set(changes.get()+1);2*changes.get()},8144=>10,_=>0
    });
    assert_eq!(changes.get(),6);
    assert!(observed.is_none());
}

#[cfg(test)]
#[test]
fn flight_permissions_staleness_and_mutation(){
    let mut memory=vec![0u32;8140/4];
    memory[2]=1;
    memory[1008..1015].copy_from_slice(&[2,140,1,11,22,33,1]);
    assert!(flight_publication(140,|n|memory[n/4]).is_empty());
    memory[6]=128;
    for frame in [50,140,230]{assert_eq!(flight_publication(frame,|n|memory[n/4]),[(11,22,33,1)]);}
    for frame in [49,231]{assert!(flight_publication(frame,|n|memory[n/4]).is_empty());}
    for token in [0,1,3]{memory[1008]=token;assert!(flight_publication(140,|n|memory[n/4]).is_empty());}
    memory[1008]=4;
    for n in [256,257,u32::MAX]{
        memory[1010]=n;assert_eq!(flight_publication(140,|p|memory[p/4]).len(),if n==256{256}else{0});
    }
    memory[1010]=1;
    let seq=std::cell::Cell::new(0u32);
    assert!(flight_publication(140,|p|if p==4032{seq.set(seq.get()+2);seq.get()}else{memory[p/4]}).is_empty());
    assert_eq!(seq.get(),12);
    memory[2]=0;assert!(flight_publication(140,|n|memory[n/4]).is_empty());
}

#[cfg(test)]
#[test]
fn unsafe_stop_only_reuses_identical_unread_tail(){
    let mut bytes=vec![0u32;SIZE/4];
    let mut ring=std::mem::ManuallyDrop::new(Ring{
        ptr:bytes.as_mut_ptr().cast(),lock:std::ptr::null_mut(),pending:[None;62],completed:Vec::new()
    });
    ring.word(8).store(1,Release);
    let t=Instant::now();
    let stop=Order{op:7,kind:0x77,seat:3,heap:82,actor:420,x:34320,y:12768,..Default::default()};
    let pending=|ring:&Ring,q|ring.stop_pending(q,777,t);
    assert!(!pending(&ring,stop));
    assert!(ring.write(stop,777,t));
    for _ in 0..16{assert!(pending(&ring,stop));}
    assert_eq!(ring.read(16),1);
    assert!(!ring.stop_pending(stop,778,t));
    assert!(!ring.stop_pending(stop,777,t+std::time::Duration::from_millis(1)));
    for q in [Order{seat:2,..stop},Order{actor:421,..stop},Order{heap:83,..stop},
              Order{kind:0x79,..stop},Order{op:1,..stop},Order{x:0,..stop},
              Order{y:0,..stop},Order{z:99,..stop},Order{flag:1,..stop},
              Order{target:42,..stop},Order{drain:Some((0,1,1)),..stop}]{
        assert!(!pending(&ring,q));
    }
    ring.byte(65).store(2,Release);
    assert!(!pending(&ring,stop));
    ring.word(20).store(1,Release);
    assert_eq!(ring.collect().len(),1);
    assert!(ring.write(stop,777,t));
    assert!(ring.write(Order{x:6456,..stop},777,t));
    assert!(!pending(&ring,stop));
    assert!(ring.write(stop,777,t));
    assert!(pending(&ring,stop));
    ring.byte(65+3*64).store(1,Release);
    assert!(!pending(&ring,stop));
    ring.word(20).store(4,Release);
    let rider=Order{kind:0x79,..stop};
    assert!(ring.write(rider,777,t));
    assert!(pending(&ring,rider));
    ring.word(8).store(0,Release);
    assert!(!pending(&ring,rider));
}

#[cfg(test)]
#[test]
fn ore_escape_end_requires_capability_identity_and_token(){
    let mut data=vec![0u32;SIZE/4];
    let mut ring=std::mem::ManuallyDrop::new(Ring{
        ptr:data.as_mut_ptr().cast(),lock:std::ptr::null_mut(),pending:[None;62],completed:Vec::new()
    });
    ring.word(8).store(1,Release);
    let q=Order{op:7,kind:ORE_ESCAPE_END,seat:3,actor:514553088,heap:1268391,flag:ORE_ESCAPE_TAG|55310,..Default::default()};
    let t=Instant::now();
    assert!(!ring.write(q,55580,t));
    ring.word(24).store(ORE_ESCAPE_CAP,Release);
    for bad in [Order{actor:0,..q},Order{heap:0,..q},Order{flag:0,..q},Order{target:4,..q},
                Order{x:1,..q},Order{y:1,..q},Order{z:YARD_EXIT,..q},Order{flag:u32::MAX,..q}]{
        assert!(!ring.write(bad,55580,t));
    }
    assert!(ring.write(q,55580,t));
    assert_eq!(ring.read(16),1);
    assert_eq!(ring.read(64+16),q.flag);
    assert_eq!(ring.read(64+8),ORE_ESCAPE_END as u32);
}

#[cfg(test)]
#[test]
fn yard_exit_requires_guard_and_both_identities(){
    let mut data=vec![0u32;SIZE/4];
    let mut ring=std::mem::ManuallyDrop::new(Ring{
        ptr:data.as_mut_ptr().cast(),lock:std::ptr::null_mut(),pending:[None;62],completed:Vec::new()
    });
    ring.word(8).store(1,Release);
    let q=Order{op:7,kind:0x77,seat:1,actor:45,heap:80,flag:122,x:5000,y:3000,z:YARD_EXIT,..Default::default()};
    let t=Instant::now();
    assert!(!ring.write(q,27,t));
    ring.word(24).store(1<<11,Release);
    for bad in [Order{actor:0,..q},Order{heap:0,..q},Order{flag:0,..q},Order{target:30,..q}]{
        assert!(!ring.write(bad,27,t));
    }
    assert!(ring.write(q,27,t));
    assert_eq!(ring.read(16),1);
    assert_eq!(ring.read(64+16),122);
    assert_eq!(ring.read(64+28),YARD_EXIT as u32);
}

#[cfg(test)]
#[test]
fn recorded_unsafe_stops_preserve_completed_retries_and_queue_boundaries(){
    let Some(root)=std::env::var_os("NX_EVIDENCE")else{return};
    let dir=std::path::Path::new(&root).join("rooms/watch23-owns-full28valley");
    let data=std::fs::read(dir.join("stops23-raw.json")).unwrap();
    let rows:Vec<serde_json::Value>=serde_json::from_slice(&data).unwrap();
    assert_eq!(rows.len(),20);
    let mut total=0;
    let mut probes=0;
    let mut failed=0;
    let mut collapsed=0;
    for row in rows {
        let [actor,heap,kind,x,y,z,target,flag]:[u32;8]=serde_json::from_value(row["order"].clone()).unwrap();
        let frame=row["frame"].as_u64().unwrap() as u32;
        let q=Order{op:7,actor,heap,kind:kind as i32,x:x as i32,y:y as i32,z:z as i32,
            seat:row["seat"].as_i64().unwrap() as i32,target,flag,drain:None,capture:0};
        let actions=row["ticks"].as_array().unwrap();
        let replies=row["ack"].as_array().unwrap();
        assert_eq!(actions.len(),replies.len());
        assert_eq!(row["failed"],0);
        assert!(matches!(row["reason"].as_str(),Some("cancel unsafe task move"|"cancel unsafe iron move")));
        probes+=row["probe_batches"].as_array().unwrap().len();
        total+=actions.len();
        if frame==11774{
            assert_eq!(actions.len(),17);
            assert!(replies.iter().all(|r|r[1]==2 && r[2]==-8));
        }
        failed+=replies.iter().filter(|r|r[1]==2).count();
        for immediate in [true,false]{
            let mut bytes=vec![0u32;SIZE/4];
            let mut ring=std::mem::ManuallyDrop::new(Ring{
                ptr:bytes.as_mut_ptr().cast(),lock:std::ptr::null_mut(),pending:[None;62],completed:Vec::new()
            });
            ring.word(8).store(1,Release);
            let t=Instant::now();
            // Start close to capacity. One free slot can cover a whole
            // burst only until the consumer advances or rejects its order.
            for i in 0..61{
                assert!(ring.write(Order{heap:i+1,actor:i+50,..q},frame,t));
            }
            for (i,r) in replies.iter().enumerate(){
                if i!=0 && ring.stop_pending(q,frame,t){
                    assert!(!immediate);
                    collapsed+=1;
                    continue
                }
                assert!(ring.write(q,frame,t));
                if immediate{
                    let end=ring.read(16);
                    let slot=64+((end-1)%62)as usize*64;
                    ring.word(slot+36).store(r[2].as_i64().unwrap() as u32,Release);
                    ring.byte(slot+1).store(r[1].as_u64().unwrap() as u8,Release);
                    if i==0{for j in 0..61{ring.byte(65+64*j).store(1,Release);}}
                    ring.word(20).store(end,Release);
                    assert!(!ring.stop_pending(q,frame,t));
                    let mut receipts=ring.collect();
                    let last=receipts.pop().unwrap();
                    assert_eq!(last.order.payload(),q.payload());
                    assert_eq!(last.code,r[2].as_i64().unwrap()as i32);
                    assert_eq!(last.status,r[1].as_u64().unwrap()as u8);
                }
            }
            assert_eq!(ring.read(16),if immediate{61+actions.len() as u32}else{62});
        }
    }
    assert_eq!((total,failed,collapsed),(126,17,106));
    assert!(probes>0);
    println!("original={total} rejected={failed} pending_duplicates={collapsed} observed_probe_batches={probes}");
}

// Both queries use the same immutable snapshot. The server may return the two
// replies in either order, in a single poll, or on separate queues. Consume both
// before decoding either payload, even when one command failed.
fn observed_pair(keys:[RunCommandAck;2],mut poll:impl FnMut(i64)->Result<Vec<CommandResult>>)
        ->Result<(cmd::ManeuverQuery,Result<cmd::TroopPathQuery>)>{
    ensure!(keys[0]!=keys[1],"duplicate observation command id");
    let mut answers:[Option<CommandResult>;2]=[None,None];
    while let Some(slot)=answers.iter().position(Option::is_none){
        let queue=keys[slot].queue_id;
        for r in poll(queue)?{
            let Some(i)=keys.iter().position(|k|k.queue_id==queue&&k.id==r.command_id)else{continue};
            ensure!(answers[i].is_none(),"duplicate observation reply");
            answers[i]=Some(r);
        }
    }
    fn decode<M:Name+Default>(r:CommandResult)->Result<M>{
        if r.result_code!=0{
            return Err(anyhow!("{} failed {} {}",M::full_name(),r.result_code,r.error_message).context(InFlight))
        }
        Ok(M::decode(&*r.result.context("missing observation result")?.value)?)
    }
    let [a,b]=answers;
    Ok((decode(a.unwrap())?,decode(b.unwrap())))
}
impl Link{
    pub(crate) fn observations(&mut self,scan:cmd::ManeuverQuery,paths:cmd::TroopPathQuery)
            ->Result<(cmd::ManeuverQuery,Result<cmd::TroopPathQuery>)>{
        ensure!(scan.include_radiation&&scan.probes.is_empty()&&!paths.units.is_empty(),
            "only independent hazard and troop reads can share an observation");
        let a:RunCommandAck=send(&mut self.0,2,scan)?;
        let b:RunCommandAck=send(&mut self.0,2,paths)?;
        observed_pair([a,b],|queue|{
            let args=Some(poll_results::Args{queue_id:queue as u64,timeout:3000});
            let response:PollResults=send(&mut self.1,5,PollResults{args,result:None})?;
            Ok(response.result.context("missing observation queue")?.results)
        })
    }
}
#[test]
fn paired24_queue_command_and_errors(){
    let scan=cmd::ManeuverQuery{frame:333,include_trees:true,include_radiation:true,..Default::default()};
    let paths=cmd::TroopPathQuery{version:1,snapshot_frame:327,terrain_frame:333,..Default::default()};
    let reply=|id,bytes|CommandResult{command_id:id,
        result:Some(prost_types::Any{value:bytes,..Default::default()}),..Default::default()};
    let a=reply(17,scan.encode_to_vec());
    let b=reply(23,paths.encode_to_vec());
    let left=RunCommandAck{id:17,queue_id:7};
    let right=RunCommandAck{id:23,queue_id:7};
    for order in [vec![vec![b.clone(),a.clone()]],vec![vec![a.clone(),b.clone()]],
        vec![vec![],vec![b.clone()],vec![a.clone()]],vec![vec![reply(20,vec![])],vec![a.clone()],vec![b.clone()]] ]{
        let mut msgs=order.into_iter();
        let (s,p)=observed_pair([left.clone(),right.clone()],|queue|{assert_eq!(queue,7);Ok(msgs.next().unwrap())}).unwrap();
        assert_eq!(msgs.len(),0);
        assert_eq!((s,p.unwrap()),(scan.clone(),paths.clone()));
    }
    let remote=RunCommandAck{id:left.id,queue_id:19};
    let (s,p)=observed_pair([left.clone(),remote],|q|Ok(match q{
        7=>vec![a.clone()],19=>vec![reply(17,paths.encode_to_vec())],_=>panic!()
    })).unwrap();
    assert_eq!((s,p.unwrap()),(scan,paths));
    let fail=|id|CommandResult{command_id:id,result_code:1,error_message:"test".into(),..Default::default()};
    let mut polls=0;
    let failed=observed_pair([left.clone(),right.clone()],|_|{
        polls+=1;if polls==2{Ok(vec![b.clone()])}else{assert_eq!(polls,1);Ok(vec![fail(17)])}
    }).unwrap_err();
    assert_eq!(polls,2);assert!(failed.is::<InFlight>());
    let (_,bad)=observed_pair([left.clone(),right.clone()],|_|Ok(vec![fail(23),a.clone()])).unwrap();
    assert!(bad.unwrap_err().is::<InFlight>());
    assert!(observed_pair([left.clone(),right.clone()],|_|Ok(vec![a.clone(),a.clone()])).is_err());
    assert!(observed_pair([left.clone(),left.clone()],|_|panic!()).is_err());
    let (_,bad)=observed_pair([left,right],|_|Ok(vec![a.clone(),reply(23,vec![255])])).unwrap();
    assert!(!bad.unwrap_err().is::<InFlight>());
}

#[cfg(test)]
#[test]
fn rescue24_pending_abandon_on_seven_house_capture(){
    let Some(root)=std::env::var_os("NX_EVIDENCE").map(std::path::PathBuf::from)else{return};
    let dir=root.join("resume24/power24orders");
    let snapshot=|f|GameState::decode(&*std::fs::read(dir.join(format!("{f}.pb"))).unwrap()).unwrap();
    let s=snapshot(11814);let live=snapshot(11877);let refunded=snapshot(11880);
    let session=s.economy_session_id;
    let owner=s.houses.iter().find(|h|h.array_index==6).unwrap().self_;
    let events:Vec<serde_json::Value>=serde_json::from_slice(&std::fs::read(dir.join("abandon.json")).unwrap()).unwrap();
    let orders:Vec<_>=events.iter().map(|e|{
        let n=|i:usize|e[i].as_u64().unwrap()as u32;
        Order{seat:n(2)as i32,op:n(3)as u8,kind:n(4)as i32,heap:n(5),flag:n(6),x:n(7)as i32,
            y:n(8)as i32,actor:n(9),target:n(10),..Default::default()}
    }).collect();
    assert_eq!(orders.len(),6);
    let mut bytes=vec![0u32;SIZE/4];
    let mut ring=std::mem::ManuallyDrop::new(Ring{
        ptr:bytes.as_mut_ptr().cast(),lock:std::ptr::null_mut(),pending:[None;62],completed:Vec::new()
    });
    ring.word(8).store(1,Release);
    for &q in &orders[..3]{
        assert!(ring.can_cancel_product(q,owner,session,11814,&s));
        assert!(ring.write(q,11814,Instant::now()));
    }
    for (i,&q) in orders[3..].iter().enumerate(){
        assert_eq!(q.payload(),orders[i].payload());
        assert!(!ring.can_cancel_product(q,owner,session,11877,&live));
        let mut next=live.clone();let mut alt=q;
        let product=next.objects.iter_mut().find(|o|o.pointer_self==q.actor).unwrap();
        product.unique_id+=1;alt.x+=1;
        assert!(ring.can_cancel_product(alt,owner,session,11877,&next));
        assert!(!ring.can_cancel_product(alt,owner,session,11877,&live));
        ring.byte(65+i*64).store(1,Release);
        assert!(!ring.can_cancel_product(q,owner,session,11877,&live));
    }
    ring.reap();
    for &q in &orders[3..]{assert!(!ring.can_cancel_product(q,owner,session,11877,&live));}
    assert_eq!(ring.collect().len(),3);
    for &q in &orders[3..]{
        assert!(ring.can_cancel_product(q,owner,session,11877,&live));
        assert!(!ring.can_cancel_product(q,owner,session,11877,&refunded));
        assert!(!ring.can_cancel_product(q,owner,session+1,11877,&live));
        assert!(!ring.can_cancel_product(q,owner,session,11878,&live));
        assert!(!ring.can_cancel_product(q,owner+1,session,11877,&live));
        assert!(!ring.can_cancel_product(Order{target:q.target+1,..q},owner,session,11877,&live));
        assert!(!ring.can_cancel_product(Order{seat:5,..q},owner,session,11877,&live));
    }
    let q=orders[0];
    assert!(ring.write(q,11877,Instant::now()));
    ring.byte(65+3*64).store(2,Release);
    assert!(ring.can_cancel_product(q,owner,session,11877,&live));
    ring.reap();assert!(ring.can_cancel_product(q,owner,session,11877,&live));
    assert_eq!(ring.collect()[0].status,2);
}

#[test]
fn execution24_unavailable_channel_cannot_redirect_to_the_player(){
    let mut bytes=vec![0u32;SIZE/4];
    let mut ring=std::mem::ManuallyDrop::new(Ring{
        ptr:bytes.as_mut_ptr().cast(),lock:std::ptr::null_mut(),pending:[None;62],completed:Vec::new()
    });
    let produce=Order{seat:1,op:1,kind:40,heap:1,target:17,..Default::default()};
    let place=Order{op:2,..produce};
    let mut blocked=Vec::new();
    for order in [produce,place]{
        blocked.push(ring.write(order,100,Instant::now()));
        assert!(!ring.occupied());
        assert!(bytes.iter().all(|&n|n==0));
    }
    assert_eq!(blocked,[false,false]);
    ring.word(8).store(1,Release);
    for order in [produce,place]{
        assert!(!ring.write(Order{seat:0,..order},100,Instant::now()));
        assert!(ring.write(order,100,Instant::now()));
    }
    assert_eq!(ring.read(16),2);
    assert_eq!(ring.read(68),1);
    assert_eq!(ring.read(132),1);
    if let Some(path)=std::env::var_os("NX_EXECUTION_RESULTS"){
        let path=std::path::PathBuf::from(path).with_extension("channel.json");
        serde_json::to_writer(std::fs::File::create_new(path).unwrap(),&blocked).unwrap();
    }
}

#[cfg(test)]
#[test]
fn simultaneous_building_receipts_keep_their_house_on_reuse() {
    let mut bytes=vec![0u32;SIZE/4];
    let mut ring=std::mem::ManuallyDrop::new(Ring{
        ptr:bytes.as_mut_ptr().cast(),lock:std::ptr::null_mut(),pending:[None;62],completed:Vec::new()
    });
    ring.word(8).store(1,Release);
    let building=ObjectTypeClass{r#type:7,array_index:3,pointer_self:91,..Default::default()};
    for turn in 0..=31 {
        let first=if turn%2==0{1}else{2};
        let second=3-first;
        let frame=100+turn;
        let start=Instant::now();
        for seat in [first,second]{
            assert!(ring.write(Order::factory(seat,&building,1),frame,start));
        }
        assert!(ring.occupied());
        assert!(ring.collect().is_empty());
        let offset=64+((2*turn)%62)as usize*64;
        for i in if turn%2==0{[0,1]}else{[1,0]}{
            let slot=offset+i*64;
            ring.word(slot+36).store(if i==0{(-5i32)as u32}else{0},Relaxed);
            ring.byte(slot+1).store(if i==0{2}else{1},Release);
        }
        ring.word(20).store(2*turn+2,Release);
        let replies=ring.collect();
        assert_eq!(replies.len(),2);
        for (seat,status,code) in [(first,2,-5),(second,1,0)]{
            let r=replies.iter().find(|r|r.order.seat==seat).unwrap();
            assert_eq!((r.order.op,r.order.kind,r.order.heap,r.order.target),(1,7,3,91));
            assert_eq!((r.frame,r.status,r.code),(frame,status,code));
        }
        assert!(!ring.occupied());
        assert!(ring.collect().is_empty());
    }
}

#[cfg(test)]
#[test]
fn chrono_carrier_metadata_requires_capability_and_pair(){
    let mut data=vec![0u32;SIZE/4];
    let mut ring=std::mem::ManuallyDrop::new(Ring{
        ptr:data.as_mut_ptr().cast(),lock:std::ptr::null_mut(),pending:[None;62],completed:Vec::new()
    });
    ring.word(8).store(1,Release);
    let now=Instant::now();
    let q=Order{op:9,kind:3,seat:2,actor:518089936,heap:1267103,target:526391088,z:1266858,
        x:25205,y:244|(177<<16),..Default::default()};
    assert!(!ring.write(q,25205,now));
    assert!(ring.write(Order{op:9,kind:2,seat:2,heap:3,x:43392,y:58496,z:q.y,..Default::default()},25205,now));
    ring.word(24).store(CHRONO_GUARD_CAP,Release);
    for bad in [Order{actor:0,..q},Order{target:0,..q},Order{heap:0,..q},Order{z:0,..q},
        Order{x:25206,..q},Order{y:-1,..q}]{
        assert!(!ring.write(bad,25205,now));
    }
    assert!(ring.write(q,25205,now));
    assert!(ring.write(Order{kind:4,..q},25361,now));
    assert_eq!(ring.read(16),3);
    assert_eq!(q.payload(),[2,3,1267103,0,25205,244|(177<<16),1266858,518089936,0,526391088]);
}

#[cfg(test)]
#[test]
fn gone_stop_needs_the_exact_expired_actor_and_keeps_the_receipt(){
    for (kind,flag) in [(0x77,0),(0x77,0x40001021),(0x79,0),(0x79,0x5146)] {
        let mut bytes=vec![0u32;SIZE/4];
        let mut ring=std::mem::ManuallyDrop::new(Ring{
            ptr:bytes.as_mut_ptr().cast(),lock:std::ptr::null_mut(),pending:[None;62],completed:Vec::new()
        });
        ring.word(8).store(1,Release);
        ring.word(16).store(61,Release);
        ring.word(20).store(61,Release);
        let t=Instant::now();
        let q=Order{op:7,actor:517474992,heap:1277382,kind,x:51904,y:49472,z:0,
            seat:4,target:0,flag,drain:None,capture:0};
        let probe=Order{x:0,y:0,flag:0,..q};
        assert!(ring.write(q,31128,t));
        let slot=64+61*64;
        assert!(ring.stop_pending(q,31128,t));
        assert!(!ring.stop_actor_gone(probe,31128,t));
        ring.word(slot+36).store((-8i32)as u32,Release);
        ring.byte(slot+1).store(2,Release);
        assert!(!ring.stop_actor_gone(probe,31128,t));
        ring.word(20).store(62,Release);
        for (status,code) in [(0,-8i32),(1,-8),(2,-9),(2,-12),(2,-20),(2,0),(2,-8)] {
            ring.word(slot+36).store(code as u32,Release);
            ring.byte(slot+1).store(status,Release);
            assert_eq!(ring.stop_actor_gone(probe,31128,t),status==2&&code == -8);
        }
        assert!(!ring.stop_actor_gone(probe,31129,t));
        assert!(!ring.stop_actor_gone(probe,31128,t+std::time::Duration::from_millis(1)));
        for changed in [Order{actor:q.actor+1,..probe},Order{heap:q.heap+1,..probe},
                        Order{seat:3,..probe},Order{kind:0x76,..probe},Order{target:44,..probe},
                        Order{op:9,..probe},Order{kind:if kind==0x77{0x79}else{0x77},..probe}]{
            assert!(!ring.stop_actor_gone(changed,31128,t));
        }
        assert!(ring.stop_actor_gone(probe,31128,t));
        assert!(ring.write(Order{heap:q.heap+1,..q},31128,t));
        assert!(!ring.stop_actor_gone(probe,31128,t));
        let ack=ring.collect();
        assert_eq!(ack.len(),1);
        assert_eq!((ack[0].order.heap,ack[0].status,ack[0].code),(q.heap,2,-8));
        assert!(ring.collect().is_empty());
    }
}


// Only the live single writer waits for a native drain. Keep write() a
// nonblocking, independently checked operation even after a successful wait.
#[derive(Default)]
pub(crate) struct Capacity {
    stalled:Option<u32>,
    spent:Duration,
}
impl Capacity {
    const LIMIT:Duration=Duration::from_secs(2);
    pub fn begin(&mut self){self.spent=Duration::ZERO;}
    pub fn space(&mut self,ring:&Ring,pause:impl FnMut())->Option<(u32,u32,Duration,bool)>{
        let head=ring.read(16);
        let tail=ring.read(20);
        let n=head.wrapping_sub(tail);
        if n<62{return None}
        if n!=62 || self.stalled==Some(head) || self.spent>=Self::LIMIT || ring.read(8)!=1{
            return Some((head,tail,Duration::ZERO,false))
        }
        let before=Instant::now();
        let mut pause=pause;
        let ok=loop{
            pause();
            let remaining=head.wrapping_sub(ring.read(20));
            if ring.read(8)!=1 || ring.read(16)!=head || remaining>62{break false}
            if before.elapsed()+self.spent>=Self::LIMIT{
                if remaining==62{self.stalled=Some(head);}
                break false
            }
            if remaining<62{self.stalled=None;break true}
        };
        let elapsed=before.elapsed();
        self.spent+=elapsed;
        Some((head,tail,elapsed,ok))
    }
}

impl RecoveryReads{
    fn save_probe(&mut self,queue:i64,r:CommandResult){
        if let Some((_,dest))=self.0.iter_mut().flatten().find(|(key,_)|key.queue_id==queue && key.id==r.command_id){
            if dest.is_none(){*dest=Some(r);}
        }
    }
    // A fresh authority check can coincide with two pipelined path reads.
    // Consume only its own response and retain both path replies, including
    // any replies appearing after this one in the same native poll.
    pub(crate) fn state(&mut self,ws:&mut Link)->Result<GameState>{
        if self.0.iter().flatten().all(|(_,r)|r.is_some()){return ws.state()}
        let key:RunCommandAck=send(&mut ws.0,2,cmd::GetGameState::default())?;
        loop{
            let args=Some(poll_results::Args{queue_id:key.queue_id as u64,timeout:3000});
            let p:PollResults=send(&mut ws.1,5,PollResults{args,result:None})?;
            let mut hit=None;
            for r in p.result.context("snapshot queue")?.results{
                if r.command_id==key.id{hit=Some(r);}else{self.save_probe(key.queue_id,r);}
            }
            if let Some(r)=hit{
                ensure!(r.result_code==0,"snapshot failed {} {}",r.result_code,r.error_message);
                let s=cmd::GetGameState::decode(&*r.result.context("snapshot result")?.value)?.state.context("snapshot")?;
                ws.2.observe(&s);
                return Ok(s)
            }
        }
    }
}

#[cfg(test)]
#[test]
fn publication_full_waits_and_keeps_exact_receipts(){
    let mut bytes=vec![0u32;SIZE/4];
    let mut ring=std::mem::ManuallyDrop::new(Ring{
        ptr:bytes.as_mut_ptr().cast(),lock:std::ptr::null_mut(),pending:[None;62],completed:Vec::new()
    });
    ring.word(8).store(1,Release);
    let q=|i:u32|Order{seat:(i%7+1) as i32,op:7,kind:119,actor:i+800,heap:i+1,..Default::default()};
    let at=Instant::now();let mut gate=Capacity::default();
    for i in 0..62{assert!(gate.space(&ring,||panic!()).is_none());assert!(ring.write(q(i),1001,at));}
    assert!(!ring.write(q(62),1001,at));
    let mut spins=0;
    let (a,b,_,ok)=gate.space(&ring,||{
        spins+=1;
        if spins==3{
            ring.word(64+36).store((-12i32)as u32,Relaxed);
            ring.byte(65).store(2,Release);
            ring.word(20).store(1,Release);
        }
    }).unwrap();
    assert_eq!((a,b,spins,ok),(62,0,3,true));
    assert!(ring.write(q(62),1001,at));
    assert!(!ring.write(q(63),1001,at));
    let got=ring.collect();
    assert_eq!(got.len(),1);
    assert_eq!((got[0].order.heap,got[0].status,got[0].code),(1,2,-12));
    for i in 0..62{ring.byte(65+i*64).store(1,Release);}
    ring.word(20).store(63,Release);
    let mut ids=ring.collect().into_iter().map(|r|r.order.heap).collect::<Vec<_>>();
    ids.sort();assert_eq!(ids,(2..=63).collect::<Vec<u32>>());
    assert!(!ring.occupied());
    for start in [0u32,u32::MAX-44]{
        let head=start.wrapping_add(62);
        ring.word(16).store(head,Release);ring.word(20).store(start,Release);
        gate.begin();
        let seen=gate.space(&ring,||ring.word(20).store(start.wrapping_add(60),Release)).unwrap();
        assert_eq!((seen.0,seen.1,seen.3),(head,start,true));
        assert!(gate.space(&ring,||panic!()).is_none());
        ring.word(20).store(start,Release);
        assert!(!gate.space(&ring,||ring.word(8).store(0,Release)).unwrap().3);
        assert!(!gate.space(&ring,||panic!()).unwrap().3);
        ring.word(8).store(1,Release);
        ring.word(20).store(start.wrapping_sub(1),Release);
        assert!(!gate.space(&ring,||panic!()).unwrap().3);
        ring.word(20).store(start,Release);
        gate.spent=Capacity::LIMIT;
        assert!(!gate.space(&ring,||panic!()).unwrap().3);
        gate.begin();
        gate.spent=Capacity::LIMIT-Duration::from_nanos(1);
        assert!(!gate.space(&ring,||std::thread::sleep(Duration::from_millis(1))).unwrap().3);
        gate.begin();
        assert!(!gate.space(&ring,||panic!()).unwrap().3);
        ring.word(20).store(head,Release);
        assert!(gate.space(&ring,||panic!()).is_none());
    }
}

#[cfg(test)]
#[test]
fn publication_poll_preserves_pending_path_replies(){
    let mut reads=RecoveryReads::default();
    for slot in 0..2{
        reads.0[slot]=Some((RunCommandAck{id:7+slot as i64,queue_id:111,..Default::default()},None));
    }
    let hit=|id|CommandResult{command_id:id,..Default::default()};
    reads.save_probe(112,hit(8));
    reads.save_probe(111,hit(9));
    assert!(!reads.ready(0)&&!reads.ready(1));
    reads.save_probe(111,hit(8));
    assert!(!reads.ready(0)&&reads.ready(1));
    reads.save_probe(111,hit(7));
    assert!(reads.ready(0)&&reads.ready(1));
    for slot in 0..2{
        assert_eq!(reads.pending_id(slot),Some((111,7+slot as i64)));
    }
}
