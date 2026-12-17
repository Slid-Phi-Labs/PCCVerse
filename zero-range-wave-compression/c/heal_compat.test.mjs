// Cross-check ZRW-Heal JS (../heal.mjs) vs the C port: identical bit streams, and identical
// decode results (including repairs and missing blocks) on streams with flipped bits.
import fs from 'fs'; import os from 'os'; import path from 'path'; import { execFileSync } from 'child_process'; import { fileURLToPath } from 'url';
import { encode, decode } from '../heal.mjs';
const HERE=path.dirname(fileURLToPath(import.meta.url)); const C=path.join(HERE,'zrw-heal'); const D=fs.mkdtempSync(path.join(os.tmpdir(),'zrwh-'))+'/';
let seed=11; const rnd=()=>{seed=(seed*1103515245+12345)&0x7fffffff; return seed/0x7fffffff;}; const ri=(a,b)=>a+Math.floor(rnd()*(b-a+1));
const packFile=(bits,n,B)=>{ const nb=bits.length, by=Buffer.alloc(20+Math.ceil(nb/8)); by.write('ZRWH',0); by.writeUInt32LE(n,4); by.writeUInt32LE(B,8); by.writeBigUInt64LE(BigInt(nb),12); for(let i=0;i<nb;i++) if(bits[i]) by[20+(i>>3)]|=1<<(i&7); return by; };
const readBits=buf=>{ const nb=Number(buf.readBigUInt64LE(12)); const b=[]; for(let i=0;i<nb;i++) b.push((buf[20+(i>>3)]>>(i&7))&1); return b; };
const series={walk:(()=>{let a=[100];for(let i=1;i<1500;i++)a.push(Math.max(0,a[i-1]+ri(-3,3)));return a;})(),
  sensor:(()=>{let a=[],v=100;for(let i=0;i<1200;i++){const m=rnd(); if(m<0.3){} else if(m<0.55) v+=1; else if(m<0.7) v-=1; else v=Math.max(0,v+Math.round((rnd()-0.5)*20)); a.push(v);} return a;})(),
  zeros:Array(700).fill(0), short:[5,6,7,9,9,9,1000,3]};
let pass=0, fails=[];
for(const [name,a] of Object.entries(series)) for(const B of [64,128]){
  const js=encode(a,B); fs.writeFileSync(D+'in.i32',Buffer.from(new Int32Array(a).buffer));
  execFileSync(C,['c',D+'in.i32',D+'c.zrwh',String(B)]); const cb=readBits(fs.readFileSync(D+'c.zrwh'));
  const same=js.length===cb.length&&js.every((x,i)=>x===cb[i]);
  // decode clean + damaged streams with both, compare value-for-value (missing = null)
  let agree=true;
  for(let t=0;t<6 && agree;t++){
    const bits=js.slice(); const flips=t===0?0:t<4?1:2; for(let f=0;f<flips;f++){ const p=ri(0,bits.length-1); bits[p]^=1; }
    const jd=decode(bits,a.length,B);
    fs.writeFileSync(D+'d.zrwh',packFile(bits,a.length,B)); execFileSync(C,['d',D+'d.zrwh',D+'out.i32'],{stdio:['ignore','ignore','pipe']});
    const cv=Array.from(new Int32Array(new Uint8Array(fs.readFileSync(D+'out.i32')).buffer));
    // C writes missing values as 0; compare against JS with null -> 0, and check C kept the same blocks
    agree = jd.length===cv.length && jd.every((x,i)=>(x===null?0:x)===cv[i]);
    if(t===0) agree = agree && jd.every((x,i)=>x===a[i]);
  }
  if(same&&agree) pass++; else fails.push(`${name} B=${B}: sameBits=${same} sameDecode=${agree}`);
}
console.log(`${pass}/${pass+fails.length} cases: identical bit streams and identical repair results`); for(const f of fails) console.log('FAIL',f);
if(fails.length) process.exitCode=1;
