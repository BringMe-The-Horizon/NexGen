use serde_json::Value;
use std::{
    collections::HashMap,
    ffi::c_void,
    sync::atomic::{AtomicU32, Ordering::*},
};
use windows_sys::Win32::{
    Foundation::CloseHandle,
    System::Memory::{
        MapViewOfFile, OpenFileMappingW, UnmapViewOfFile, FILE_MAP_READ, MEMORY_MAPPED_VIEW_ADDRESS,
    },
};
#[derive(Clone,Copy,Debug)]
pub struct Super {
    pub seat:i32,
    pub index:u32,
    pub kind:u32,
    pub ready:bool,
    pub radius:f64,
}
// Native Genetic Mutator event. Product identities are recorded by the
// engine and cannot be inferred from a nearby infantry type or owner.
pub type Mutation=(u32,u32,i32,i32,i32,Vec<(u32,u32)>);
#[derive(Clone, Default)]
pub struct Intel {
    pub mutations:Vec<Mutation>,
    pub controllers: Vec<Controller>,
    pub infiltration: HashMap<(u32, u32), (bool, bool)>,
    pub frame: u32,
    pub pid:u32,
    pub walls:Vec<(i32,i32,i32)>,
    pub shields: HashMap<u32, u32>,
    pub shield_time: HashMap<(u32,u32),i32>,
    pub buildings: HashMap<u32, (u32, i32, bool)>,
    pub supers: Vec<Super>,
    pub utility_charges: HashMap<(i32,u32),(u32,i32)>,
    pub hazards: Vec<(i32, i32, i32, f64, u32)>,
    pub reactors: Vec<(u32,u32,i32,i32,i32)>,
}
#[derive(Clone)]
pub struct Controller {
    pub house: i32,
    pub ptr: u32,
    pub uid: u32,
    pub count: usize,
    pub red: i32,
    pub owned: Vec<(u32, u32)>,
}
pub struct Feed(*mut c_void, Option<u32>);
impl Drop for Feed {
    fn drop(&mut self) {
        unsafe {
            UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS { Value: self.0 });
        }
    }
}
impl Feed {
    pub fn open() -> Option<Self> {
        unsafe {
            let name: Vec<_> = "NexGenSpecial".encode_utf16().chain(Some(0)).collect();
            let h = OpenFileMappingW(FILE_MAP_READ, 0, name.as_ptr());
            if h.is_null() {
                return None;
            }
            let map = MapViewOfFile(h, FILE_MAP_READ, 0, 0, 262144);
            CloseHandle(h);
            if map.Value.is_null() {
                None
            } else {
                Some(Self(map.Value,None))
            }
        }
    }
    pub fn refresh(&mut self, f:u32, intel:&mut Intel)->bool {
        let ptr=self.0;
        Self::poll(f, &mut self.1, intel, |n|unsafe{(&*ptr.cast::<AtomicU32>().add(n)).load(Acquire)})
    }
    // Always check publication on a decision, including short raid cycles.
    // Share one immutable publication across seats. Only a new sequence
    // requires copying the payload and parsing JSON.
    fn poll(f:u32,last:&mut Option<u32>,intel:&mut Intel,word:impl Fn(usize)->u32)->bool{
        for _ in 0..3 {
            let seq=word(0);
            if seq&1!=0{continue}
            let pid=word(2);
            let len=word(3) as usize;
            if pid==0||word(1)!=1||len==0||len>262144-16{continue}
            if *last==Some(seq)&&intel.pid==pid {
                std::sync::atomic::fence(Acquire);
                if word(0)!=seq{continue}
                return f.abs_diff(intel.frame)<=150
            }
            let mut bytes=Vec::with_capacity(len+3);
            for i in 0..len.div_ceil(4){bytes.extend(word(4+i).to_le_bytes())}
            std::sync::atomic::fence(Acquire);
            if word(0)!=seq{continue}
            let Some(new)=Self::decode(f,pid,&bytes[..len])else{return false};
            *intel=new;
            *last=Some(seq);
            return true
        }
        false
    }
    pub(crate) fn decode(f:u32,pid:u32,bytes:&[u8])->Option<Intel>{
        let data: Value = serde_json::from_slice(bytes).ok()?;
        if pid==0||data["pid"].as_u64()?!=pid as u64{return None}
        let frame = u32::try_from(data["frame"].as_u64()?).ok()?;
        if f.abs_diff(frame) > 150 {
            return None;
        }
        let mut intel = Intel {
            frame,
            pid:data["pid"].as_u64().unwrap_or(0) as u32,
            walls:data["walls"].as_array().into_iter().flatten().filter_map(|a|Some((a[0].as_i64()? as i32,a[1].as_i64()? as i32,a[2].as_i64()? as i32))).collect(),
            ..Default::default()
        };
        for key in [
            "supers",
            "utility_charges",
            "units",
            "buildings",
            "hazards",
            "reactors",
            "mutations",
            "captives",
        ] {
            let Some(items) = data[key].as_array() else {
                continue;
            };
            for item in items {
                let at = |i: usize| item[i].as_i64().unwrap_or_default() as i32;
                match key {
                    "mutations" => {
                        if let Ok(event)=serde_json::from_value::<Mutation>(item.clone()){
                            intel.mutations.push(event);
                        }
                    }
                    "captives" => {
                        if let Some(list) = item[5].as_array() {
                            let owned = list
                                .iter()
                                .filter_map(|s| {
                                    Some((s[0].as_u64()? as u32, s[1].as_u64()? as u32))
                                })
                                .collect();
                            intel.controllers.push(Controller {
                                house: at(0),
                                ptr: at(1) as _,
                                uid: at(2) as _,
                                count: at(3).max(0) as _,
                                red: at(4),
                                owned,
                            });
                        }
                    }
                    "utility_charges" => {
                        if let (Some(seat),Some(index),Some(uid),Some(ready)) =
                            (item[0].as_i64(),item[1].as_u64(),item[2].as_u64(),item[3].as_i64()){
                            if uid!=0{intel.utility_charges.insert((seat as _,index as _),(uid as _,ready as _));}
                        }
                    }
                    "supers" => {
                        if let (Some(seat),Some(index),Some(kind),Some(ready),Some(radius))=
                            (item[0].as_i64(),item[1].as_u64(),item[2].as_u64(),item[3].as_i64(),item[4].as_f64()){
                            intel.supers.push(Super{seat:seat as _,index:index as _,kind:kind as _,ready:ready>0,radius});
                        }
                    }
                    "units" => {
                        intel.shields.insert(at(0) as _, at(1) as _);
                        intel.shield_time.insert((at(0) as _,at(1) as _),at(3));
                    }
                    "buildings" => {
                        intel
                            .infiltration
                            .insert((at(0) as _, at(1) as _), (at(6) != 0, at(7) != 0));
                        intel.buildings.insert(
                            at(0) as _,
                            (
                                at(1) as _,
                                if at(2) == 0 { 0 } else { at(3) - at(4) },
                                at(5) != 0,
                            ),
                        );
                    }
                    "hazards" => intel.hazards.push((
                        at(1),
                        at(3),
                        at(4),
                        item[5].as_f64().unwrap_or(0.),
                        at(6) as u32,
                    )),
                    "reactors" => {
                        if item.as_array().is_some_and(|v|v.len()>=5&&v[..5].iter().all(|n|n.is_i64())){
                            intel.reactors.push((at(0) as _,at(1) as _,at(2),at(3),at(4)));
                        }
                    }
                    _ => {}
                }
            }
        }
        Some(intel)
    }
}

// Track actual command publication, not a decision timer. Recalculate on every
// task tick. Other seats, types and fresh charges remain immediately eligible.
#[derive(Default)]
pub(crate) struct UtilityReceipts {
    entries: HashMap<(i32,u32),Charge>,
}
#[derive(Clone,Copy)]
struct Charge {
    identity:(u32,i32),
    sent:u32,
    consumed:bool,
}
impl UtilityReceipts {
    pub fn identity(intel:&Intel,q:&crate::bridge::Order)->Option<(u32,i32)>{
        if q.op!=9 || q.kind!=1{return None}
        intel.utility_charges.get(&(q.seat,q.heap)).copied()
    }
    pub fn duplicate(&self,q:&crate::bridge::Order,identity:(u32,i32))->Option<&'static str>{
        let e=self.entries.get(&(q.seat,q.heap))?;
        (e.identity==identity).then_some(if e.consumed{"consumed"}else{"in flight"})
    }
    pub fn sent(&mut self,q:&crate::bridge::Order,identity:(u32,i32),sent:u32){
        self.entries.insert((q.seat,q.heap),Charge{identity,sent,consumed:false});
    }
    pub fn receipt(&mut self,r:&crate::bridge::Receipt){
        let q=r.order;
        if q.op!=9 || q.kind!=1{return}
        let key=(q.seat,q.heap);
        let Some(e)=self.entries.get_mut(&key)else{return};
        if e.sent!=r.frame || e.consumed{return}
        if r.status==1{e.consumed=true;}else{self.entries.remove(&key);}
    }
}

#[test]
fn charge23_native_identity_and_receipts(){
    use crate::bridge::{Order,Receipt};
    let read=|data:&[u8]|Feed::decode(1203,10,data).unwrap();
    let mut book=UtilityReceipts::default();
    let q=Order{op:9,kind:1,seat:1,heap:6,x:100,y:100,..Default::default()};
    let old=read(br#"{"frame":1200,"pid":10,"supers":[[1,6,4,1,0]]}"#);
    assert_eq!(old.supers.len(),1);
    assert_eq!(UtilityReceipts::identity(&old,&q),None);
    let pub1=read(br#"{"frame":1200,"pid":10,"supers":[[1,6,4,1,0]],"utility_charges":[[1,6,42,1198],[2,6,31,1199],[1,11,55,1197]]}"#);
    let cycle=UtilityReceipts::identity(&pub1,&q).unwrap();
    assert!(book.duplicate(&q,cycle).is_none());
    let reply=|frame,status|Receipt{order:q,status,code:if status==1{0}else{-20},frame,age:0.0};
    book.sent(&q,cycle,1203);
    assert_eq!(book.duplicate(&Order{x:821,..q},cycle),Some("in flight"));
    for other in [Order{seat:2,..q},Order{heap:11,..q}]{
        assert!(book.duplicate(&other,UtilityReceipts::identity(&pub1,&other).unwrap()).is_none());
    }
    for other in [Order{kind:2,..q},Order{kind:0,..q},Order{op:7,..q}]{
        assert!(UtilityReceipts::identity(&pub1,&other).is_none());
    }
    book.receipt(&reply(1203,2));
    assert!(book.duplicate(&q,cycle).is_none());
    book.sent(&q,cycle,1204);
    book.receipt(&reply(1203,1));
    assert_eq!(book.duplicate(&q,cycle),Some("in flight"));
    book.receipt(&reply(1204,1));
    book.receipt(&reply(1204,2));
    assert_eq!(book.duplicate(&q,cycle),Some("consumed"));
    assert!(book.duplicate(&q,(43,1198)).is_none());
    assert!(book.duplicate(&q,(42,1205)).is_none());
    book.sent(&q,(42,1205),1206);
    book.receipt(&reply(1204,2));
    assert_eq!(book.duplicate(&q,(42,1205)),Some("in flight"));
}

#[test]
fn special26_live_publications_and_racing_headers() {
    use std::{cell::Cell,fs,path::PathBuf};
    let Some(root)=std::env::var_os("NX_EVIDENCE") else{return};
    let cases:Vec<Value>=serde_json::from_slice(&fs::read(PathBuf::from(root).join("publish26-cases.json")).unwrap()).unwrap();
    let mut last=None;
    let mut intel=Intel::default();
    let mut accepted=0;
    let mut hits=0;
    let mut audit=Vec::new();
    for (i,t) in cases.iter().enumerate() {
        if t[6]==true {last=None;intel=Intel::default();}
        let text=t[2].as_str().unwrap();
        let mut bytes=(0..text.len()).step_by(2).map(|j|u8::from_str_radix(&text[j..j+2],16).unwrap()).collect::<Vec<_>>();
        bytes.resize(bytes.len().next_multiple_of(4),0);
        let word=|j:usize|u32::from_le_bytes(bytes[4*j..4*j+4].try_into().unwrap());
        let changes=Cell::new(t[3].as_u64().unwrap());
        let reads=Cell::new(0usize);
        let seq=Cell::new(word(0));
        let clock=t[1].as_u64().unwrap() as u32;
        let ok=Feed::poll(clock,&mut last,&mut intel,|n|{
            if n==0{return seq.get()}
            if n>=4{
                reads.set(reads.get()+1);
                if n==4&&changes.get()>0 {
                    changes.set(changes.get()-1);seq.set(seq.get().wrapping_add(2));
                }
            }
            word(n)
        });
        let d=&t[4];
        assert_eq!(ok,!d.is_null(),"case {i} {}",t[0]);
        audit.push((i,clock,ok,reads.get(),last));
        if !ok{intel=Intel::default();continue}
        accepted+=1;
        if reads.get()==0{hits+=1;}
        assert_eq!(d["frame"],intel.frame);
        assert_eq!(d["pid"],intel.pid);
        let rows=|k:&str|d[k].as_array().unwrap();
        assert_eq!(rows("supers").len(),intel.supers.len());
        for (want,g) in rows("supers").iter().zip(&intel.supers){
            assert_eq!(want[0],g.seat);assert_eq!(want[1],g.index);
            assert_eq!(want[2],g.kind);assert_eq!(want[3],i32::from(g.ready));
            assert_eq!(want[4].as_f64().unwrap().to_bits(),g.radius.to_bits());
        }
        let u=|x:&Value|x.as_u64().unwrap() as u32;
        let n=|x:&Value|x.as_i64().unwrap() as i32;
        for x in rows("units"){
            assert_eq!(intel.shields[&u(&x[0])],u(&x[1]));
            assert_eq!(intel.shield_time[&(u(&x[0]),u(&x[1]))],n(&x[3]));
        }
        assert_eq!(intel.shields.len(),rows("units").len());
        for x in rows("buildings"){
            let ptr=u(&x[0]);let uid=u(&x[1]);
            assert_eq!(intel.infiltration[&(ptr,uid)],(n(&x[6])!=0,n(&x[7])!=0));
            assert_eq!(intel.buildings[&ptr],(uid,if n(&x[2])==0{0}else{n(&x[3])-n(&x[4])},n(&x[5])!=0));
        }
        assert_eq!(intel.buildings.len(),rows("buildings").len());
        assert_eq!(intel.controllers.len(),rows("captives").len());
        for (x,g) in rows("captives").iter().zip(&intel.controllers){
            assert_eq!(serde_json::json!([g.house,g.ptr,g.uid,g.count,g.red,g.owned]),*x);
        }
        for x in rows("utility_charges"){
            assert_eq!(intel.utility_charges[&(n(&x[0]),u(&x[1]))],(u(&x[2]),n(&x[3])));
        }
        assert_eq!(intel.hazards.len(),rows("hazards").len());
        for (x,g) in rows("hazards").iter().zip(&intel.hazards){
            assert_eq!(*g,(n(&x[1]),n(&x[3]),n(&x[4]),x[5].as_f64().unwrap(),u(&x[6])));
        }
        assert_eq!(d["mutations"],serde_json::json!(intel.mutations));
        assert_eq!(d["reactors"],serde_json::json!(intel.reactors));
        assert_eq!(d["walls"],serde_json::json!(intel.walls));
    }
    if let Some(path)=std::env::var_os("NX_PUB26_RESULTS"){
        fs::write(path,serde_json::to_vec(&audit).unwrap()).unwrap();
    }
    eprintln!("{} publication reads, {accepted} valid, {hits} stable cached",cases.len());
    assert_eq!((cases.len(),accepted),(659,520));assert!(hits>300);
}

#[test]
fn special24_publication_guard_and_products(){
    use std::cell::Cell;
    let payload=br#"{"pid":41,"frame":611,"supers":[[1,9,7,1,3.75]],"units":[[6,7,1,144]],"mutations":[[9,600,1,13,15,[[101,201],[102,202]]],[1,1,2,3],[10,600,2,3,4,[[5,6]]]]}"#;
    let mut block=vec![2u32,1,41,payload.len() as u32];
    for chunk in payload.chunks(4){
        let mut v=[0u8;4];v[..chunk.len()].copy_from_slice(chunk);
        block.push(u32::from_le_bytes(v));
    }
    let mut last=None;
    let mut intel=Intel::default();
    let attempts=Cell::new(0);
    let ok=Feed::poll(610,&mut last,&mut intel,|n|{
        if n==0{
            attempts.set(attempts.get()+1);
            return match attempts.get(){1=>1,2=>2,_=>4}
        }
        block[n]
    });
    assert!(ok);
    assert_eq!((attempts.get(),last),(5,Some(4)));
    assert_eq!(intel.mutations,[(9,600,1,13,15,vec![(101,201),(102,202)]),(10,600,2,3,4,vec![(5,6)])]);
    assert_eq!(intel.shield_time[&(6,7)],144);
    assert_eq!(intel.supers[0].radius,3.75);
    let cached=|n:usize|{assert!(n<4);if n==0{4}else{block[n]}};
    assert!(Feed::poll(761,&mut last,&mut intel,cached));
    assert!(!Feed::poll(762,&mut last,&mut intel,cached));
    assert!(!Feed::poll(460,&mut last,&mut intel,cached));
    let n=Cell::new(0);
    assert!(!Feed::poll(611,&mut last,&mut intel,|_|{n.set(n.get()+1);7}));
    assert_eq!(n.get(),3);
    for (i,bad) in [(1,0),(1,2),(2,0),(2,42),(3,0),(3,262129)]{
        assert!(!Feed::poll(611,&mut last,&mut intel,|j|if j==i{bad}else{block[j]}));
    }
    assert!(Feed::decode(1,41,br#"{"pid":41,"frame":4294967297}"#).is_none());
    assert!(Feed::decode(611,41,&payload[..payload.len()-1]).is_none());
    // A second valid publication within the previous 15-frame window wins.
    assert!(Feed::poll(612,&mut last,&mut intel,|j|block[j]));
    assert_eq!(last,Some(2));
}
