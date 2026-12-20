// SPDX-License-Identifier: MIT
use std::{env,fs,collections::BTreeSet};
fn main(){
    let mut buffers=Vec::new();
    let mut count=0;
    let mut tables=0;
    let mut done=false;
    let text=fs::read_to_string(env::args_os().nth(1).unwrap()).unwrap();
    for line in text.lines(){
        assert!(!done);
        if line.starts_with("DEVICE name=V3D") {continue;}
        if line=="SHIM_RECORD_ONLY" {done=true;continue;}
        if let Some(values)=line.strip_prefix("RES_ALLOC "){
            assert_eq!(count,0);
            let id:u32=values.strip_suffix(" address=0").unwrap().parse().unwrap();
            assert!(id>0 && !buffers.contains(&id));
            buffers.push(id);
            continue;
        }
        if let Some(table)=line.strip_prefix("TABLE "){
            let t:u32=table.parse().unwrap();
            assert!(t>0 && !buffers.contains(&t));
            tables+=1;
            continue;
        }
        let list:Vec<u32>=line.strip_prefix("RES_CSD ").unwrap().split_whitespace().map(|v|v.parse().unwrap()).collect();
        assert_eq!(buffers.len(),3);
        let use_b=[false,true,false,true,true,false,false,true,false,true][count/16];
        let ids:BTreeSet<_>=list.iter().copied().collect();
        assert_eq!(ids.len(),list.len());
        assert!(ids.contains(&buffers[2]) && ids.contains(&buffers[use_b as usize]));
        assert!(!ids.contains(&buffers[(!use_b) as usize]));
        count+=1;
    }
    assert!(done);
    assert_eq!(tables,0,"unexpected GPU descriptor table in static fixture");
    assert_eq!(count,160);
    println!("HANDLES_OK jobs={count} table_reads={tables}");
}
