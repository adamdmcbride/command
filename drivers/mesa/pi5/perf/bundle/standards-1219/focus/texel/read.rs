// SPDX-License-Identifier: MIT
use std::{env,fs};
fn main(){
    let mut all=Vec::new();
    let a=(0x23456781u32,17,0x45678abc,197);
    let b=(0xfedcba98u32,103,0x01234567,271);
    for (base,step,xor,bias) in [a,b,a,b,b,a,a,b,a,b] {
        let mut row=[0x7f1234feu32;288];
        for block in 0..16{
            for lane in 0..16{
                let i=block*16+lane;
                row[i+16]=(base+step*i as u32)^(xor+bias*block as u32);
            }
        }
        for x in row{all.extend(x.to_le_bytes());}
    }
    let path=env::args_os().nth(1).unwrap();
    if path=="--expected" {
        use std::io::Write;
        std::io::stdout().write_all(&all).unwrap();
        return;
    }
    let bytes=fs::read(path).unwrap();
    assert_eq!(bytes.len(),all.len());
    for (i,(x,y)) in bytes.iter().zip(all).enumerate(){
        assert_eq!(*x,y,"byte {i}");
    }
    println!("WORDS_OK texel=0101100101 dispatches=160 data=2560 guards=320");
}
