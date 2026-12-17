// ZRW-Heal: independent blocks + sync marker + bit stuffing + CRC-16.
// Decoder repairs any single flipped bit per damaged region (payload, header, or marker) by trial-and-verify.
import { ZeroRangeWave } from './index.mjs';
const MARK=[0,1,1,1,1,1,1,1,1,0], RUN=7, IDXB=4, CK=16;
const z=new ZeroRangeWave();
function crc16(bits,k){let h=(0xFFFF^(k*40503))&0xFFFF;for(const b of bits){const top=(h>>15)&1;h=((h<<1)&0xFFFF)|0;if(top^b)h^=0x1021;}return h;}
function stuff(bits){const o=[];let c=0;for(const b of bits){o.push(b);if(b){if(++c===RUN){o.push(0);c=0;}}else c=0;}return o;}
function unstuff(bits){const o=[];let c=0;for(let i=0;i<bits.length;i++){const b=bits[i];o.push(b);if(b){if(++c===RUN){i++;c=0;}}else c=0;}return o;}
const toBits=(v,w)=>{const r=[];for(let i=w-1;i>=0;i--)r.push((v>>i)&1);return r;};
const fromBits=(a,s,w)=>{let v=0;for(let i=0;i<w;i++)v=(v<<1)|a[s+i];return v;};
export function encode(data,B){
  const out=[];
  for(let s=0,k=0;s<data.length;s+=B,k++){const pay=z.encodeBits(data.slice(s,s+B));
    out.push(...MARK,...stuff([...toBits(k&15,IDXB),...toBits(crc16(pay,k),CK),...pay]));}
  return out;
}
function findMarks(bits,a=0,e=bits.length){const st=[];for(let i=a;i+MARK.length<=e;i++){let m=true;for(let j=0;j<MARK.length;j++)if(bits[i+j]!==MARK[j]){m=false;break;}if(m){st.push(i);i+=MARK.length-1;}}return st;}
// Parse one chunk (bits after a marker). Returns {k,vals} if it verifies for some slot near `near`, else null.
function parseChunk(chunk,near,nb,n,B){
  const p=unstuff(chunk); if(p.length<IDXB+CK) return null;
  const idx=fromBits(p,0,IDXB), h=fromBits(p,IDXB,CK), pay=p.slice(IDXB+CK);
  for(let k=Math.max(0,near-3);k<Math.min(nb,near+40);k++){
    if((k&15)!==idx||crc16(pay,k)!==h) continue;
    let vals;try{vals=z.decodeBits(pay);}catch{continue;}
    if(vals.length===Math.min(B,n-k*B)) return {k,vals};
  }
  return null;
}
// Parse a span [a,e) assumed to begin at a marker; returns list of verified blocks or null if any chunk fails.
function parseSpan(bits,a,e,near,nb,n,B){
  const st=findMarks(bits,a,e); if(!st.length||st[0]!==a) return null;
  const res=[]; let nr=near;
  for(let q=0;q<st.length;q++){const s=st[q]+MARK.length, t=q+1<st.length?st[q+1]:e;
    const r=parseChunk(bits.slice(s,t),nr,nb,n,B); if(!r) return null; res.push(r); nr=r.k+1;}
  return res;
}
export function decode(bits,n,B,stats={}){
  const nb=Math.ceil(n/B), blocks=new Array(nb).fill(null);
  const st=findMarks(bits); const ends=st.map((s,q)=>q+1<st.length?st[q+1]:bits.length);
  const parsed=st.map(()=>null); let near=0;
  for(let q=0;q<st.length;q++){const r=parseChunk(bits.slice(st[q]+MARK.length,ends[q]),near,nb,n,B);parsed[q]=r;if(r)near=r.k+1;}
  // Damaged regions: maximal runs of failing chunks (plus a leading region if the first marker is gone).
  const regions=[]; let q=0;
  if(!st.length) regions.push([0,bits.length,0]); else if(st[0]>0) regions.push([0,st[0],0]);
  while(q<st.length){ if(parsed[q]){q++;continue;} let r=q; while(r<st.length&&!parsed[r]) r++;
    const prevK=q>0&&parsed[q-1]?parsed[q-1].k+1:0; regions.push([st[q],ends[r-1],prevK]); q=r; }
  for(const [a,e,nr] of regions){
    // Widen by a marker on the left so a damaged marker can be repaired.
    const A=Math.max(0,a-MARK.length), w=bits.slice(); let fixed=null;
    for(let p=A;p<e&&!fixed;p++){ w[p]^=1;
      const ms=findMarks(w,A,e); if(ms.length){ const res=parseSpan(w,ms[0],e,nr,nb,n,B); if(res) fixed=res; }
      w[p]^=1; }
    if(fixed){ stats.repaired=(stats.repaired||0)+1; for(const r of fixed) parsed.push(r); }
    else stats.lost=(stats.lost||0)+1;
  }
  for(const r of parsed) if(r&&!blocks[r.k]) blocks[r.k]=r.vals;
  const out=[]; for(let k=0;k<nb;k++){const len=Math.min(B,n-k*B); if(blocks[k]) out.push(...blocks[k]); else for(let i=0;i<len;i++) out.push(null);}
  return out;
}
