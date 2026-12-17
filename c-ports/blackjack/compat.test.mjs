// Cross-check Blackjack JS (index.js) vs the C port: identical bytes + cross-decoding, all four APIs.
import fs from 'fs'; import os from 'os'; import path from 'path'; import { execFileSync } from 'child_process'; import { fileURLToPath } from 'url';
const HERE=path.dirname(fileURLToPath(import.meta.url));
const JS=process.env.BLACKJACK_JS; if(!JS){ console.error('Set BLACKJACK_JS to blackjack-compression/index.js'); process.exit(2); }
const bj=await import(JS); const C=path.join(HERE,'bj'); const D=fs.mkdtempSync(path.join(os.tmpdir(),'bjc-'))+'/';
let seed=5; const rnd=()=>{seed=(seed*1103515245+12345)&0x7fffffff; return seed/0x7fffffff;}; const ri=(a,b)=>a+Math.floor(rnd()*(b-a+1));
const run=(mode,dir,inBuf)=>{ fs.writeFileSync(D+'in',inBuf); execFileSync(C,[mode,dir,D+'in',D+'out']); return fs.readFileSync(D+'out'); };
const i32=a=>Buffer.from(new Int32Array(a).buffer), u64=a=>Buffer.from(new BigUint64Array(a.map(BigInt)).buffer);
const eqArr=(a,b)=>a.length===b.length&&a.every((x,i)=>Number(x)===Number(b[i]));
let pass=0, fails=[];
function check(name,ok){ if(ok) pass++; else fails.push(name); }
// ints
const ints={empty:[],one:[7],zeros:Array(500).fill(0),ramp:Array.from({length:800},(_,i)=>i),self:[0,1e6,1000001,1000002],tri:[1,3,6,10,15],
  big:[0,1073741824,1073741825], walk:(()=>{let a=[500];for(let i=1;i<3000;i++)a.push(Math.max(0,a[i-1]+ri(-2,2)));return a;})()};
for(let t=0;t<60;t++){ const n=ri(1,2000), m=t%5; let a=[ri(0,5000)]; for(let i=1;i<n;i++){ const p=a[i-1]; a.push(m==0?Math.max(0,p+ri(-3,3)):m==1?ri(0,20):m==2?(rnd()<0.05?ri(0,2e9):Math.max(0,p+ri(-1,1))):m==3?Math.max(0,p+ri(-200,200)):Math.max(0,2*p-(a[i-2]??p)+ri(-1,1))); } ints['fuzz'+t]=a; }
for(const [k,a] of Object.entries(ints)){ const js=Buffer.from(bj.compress(a)); const c=run('ints','c',i32(a));
  const cd=Array.from(new Int32Array(new Uint8Array(run('ints','d',js)).buffer)); const jd=bj.decompress(new Uint8Array(c));
  check('ints:'+k, Buffer.compare(js,c)===0 && eqArr(cd,a) && eqArr(jd,a)); }
// bytes + file
const files={empty:Buffer.alloc(0),tiny:Buffer.from('aaaa'),text:fs.readFileSync(path.join(HERE,'blackjack.c')),
  js:fs.readFileSync(JS), rand:Buffer.from(Array.from({length:20000},()=>ri(0,255))), rep:Buffer.from('error: disk full\n'.repeat(500)),
  bin:fs.readFileSync(C).subarray(0,60000)};
for(const [k,b] of Object.entries(files)){
  const jsB=Buffer.from(bj.compressBytes(new Uint8Array(b))), cB=run('bytes','c',b);
  check('bytes:'+k, Buffer.compare(jsB,cB)===0 && Buffer.compare(run('bytes','d',jsB),b)===0 && Buffer.compare(Buffer.from(bj.decompressBytes(new Uint8Array(cB))),b)===0);
  const jsF=Buffer.from(bj.compressFileV3(new Uint8Array(b))), cF=run('file','c',b);
  check('file:'+k, Buffer.compare(jsF,cF)===0 && Buffer.compare(run('file','d',jsF),b)===0 && Buffer.compare(Buffer.from(bj.decompressFileV3(new Uint8Array(cF))),b)===0);
}
// sets
const sets={self:[1,5,10,100],one:[42],small:[0,1,2,3],big:[3,99999,123456789,999999999999999]};
for(let t=0;t<20;t++){ const s=new Set(); const n=ri(1,60), mx=[100,10000,1e7,1e12][t%4]; while(s.size<n) s.add(ri(0,mx)); sets['fuzz'+t]=[...s]; }
for(const [k,a] of Object.entries(sets)){ const js=Buffer.from(bj.compressSet(a)); const c=run('set','c',u64(a));
  const sorted=[...a].sort((x,y)=>x-y); const cd=Array.from(new BigUint64Array(new Uint8Array(run('set','d',js)).buffer)); const jd=bj.decompressSet(new Uint8Array(c));
  check('set:'+k, Buffer.compare(js,c)===0 && eqArr(cd,sorted) && eqArr(jd,sorted)); }
console.log(`${pass}/${pass+fails.length} identical bytes + cross-decode OK`); for(const f of fails) console.log('FAIL',f);
if(fails.length) process.exitCode=1;
