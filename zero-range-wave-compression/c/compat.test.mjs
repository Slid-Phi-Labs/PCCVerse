// Cross-check: JS ZRW v5.1 vs C port, byte-for-byte, both directions.
import fs from 'fs'; import { execFileSync } from 'child_process';
import { ZeroRangeWave } from '../index.mjs';
import os from 'os'; import path from 'path'; import { fileURLToPath } from 'url';
const HERE=path.dirname(fileURLToPath(import.meta.url)); const C=path.join(HERE,'zrw'); const D=fs.mkdtempSync(path.join(os.tmpdir(),'zrwc-'))+'/';
let seed=1; const rnd=()=>{seed=(seed*1103515245+12345)&0x7fffffff; return seed/0x7fffffff;};
const ri=(a,b)=>a+Math.floor(rnd()*(b-a+1));
const cases={};
cases.empty=[]; cases.one=[5]; cases.zeros=Array(10000).fill(0); cases.ramp=Array.from({length:3000},(_,i)=>i);
cases.down=Array.from({length:3000},(_,i)=>5000-i); cases.tri=Array.from({length:500},(_,i)=>i*(i+1)/2);
cases.walk=(()=>{let a=[1000];for(let i=1;i<20000;i++)a.push(a[i-1]+ri(-3,3));return a;})();
cases.neg_walk=(()=>{let a=[0];for(let i=1;i<5000;i++)a.push(a[i-1]+ri(-2,1));return a;})();
cases.jumpy=(()=>{let a=[];for(let i=0;i<8000;i++)a.push(ri(0,1)?ri(0,50):ri(0,100000));return a;})();
cases.periodic=(()=>{const p=Array.from({length:37},()=>ri(0,500));return Array.from({length:20000},(_,i)=>p[i%37]+(i%1000===0?1:0));})();
cases.bytes=Array.from(fs.readFileSync(path.join(HERE,'zrw.c')).slice(0,30000));
cases.mixed=(()=>{let a=[];while(a.length<30000){const t=ri(0,5),L=ri(1,60),v=ri(0,2000);for(let j=0;j<L;j++)a.push(t==0?v:t==1?v+j:t==2?v+2*j:t==3&&a.length>40?a[a.length-37]:ri(0,3000));}return a;})();
cases.big=(()=>{let a=[2**31-10];for(let i=1;i<3000;i++)a.push(Math.max(0,Math.min(2**31-1,a[i-1]+ri(-100000,100000))));return a;})();
for(let t=0;t<40;t++){ const n=ri(1,4000), mode=t%4; let a=[ri(0,1000)]; for(let i=1;i<n;i++){ const p=a[i-1]; a.push(mode==0?Math.max(0,p+ri(-5,5)):mode==1?ri(0,9):mode==2?(rnd()<0.1?ri(0,100000):Math.max(0,p+ri(-1,1))):(i>20&&rnd()<0.5?a[i-ri(2,20)]:ri(0,300))); } cases['fuzz'+t]=a; }
let pass=0, fail=[];
for(const [name,a] of Object.entries(cases)){
  const js=new ZeroRangeWave().encode(a);
  fs.writeFileSync(D+'in.i32',Buffer.from(new Int32Array(a).buffer));
  execFileSync(C,['c',D+'in.i32',D+'c.zrw']); const cb=fs.readFileSync(D+'c.zrw');
  const same=Buffer.compare(Buffer.from(js),cb)===0;
  fs.writeFileSync(D+'js.zrw',Buffer.from(js)); execFileSync(C,['d',D+'js.zrw',D+'out.i32']);
  const o=Array.from(new Int32Array(new Uint8Array(fs.readFileSync(D+'out.i32')).buffer));
  const cdec=o.length===a.length&&o.every((x,i)=>x===a[i]);
  const jdec=new ZeroRangeWave().decode(new Uint8Array(cb)); const jok=jdec.length===a.length&&jdec.every((x,i)=>x===a[i]);
  if(same&&cdec&&jok) pass++; else fail.push(`${name}: sameBytes=${same} CdecJS=${cdec} JSdecC=${jok} (js ${js.length}B, c ${cb.length}B)`);
}
if(fail.length) process.exitCode=1;
console.log(`${pass}/${Object.keys(cases).length} cases identical bytes + cross-decode OK`); for(const f of fail) console.log('FAIL',f);
