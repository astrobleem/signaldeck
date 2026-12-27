import math, struct, sys, os
from collections import defaultdict
from sf2utils.sf2parse import Sf2File
import mido
HDR=struct.Struct("<4sHHI")
WAVE=struct.Struct("<IIIIHBb")
ZONE=struct.Struct("<8B9H2BhH")
MAX_TRACKS=32  # midi/SMF.H SMF_MAX_TRACKS
MAX_DRAM=131072  # gusmidi.c RAMLIMIT (GFB1 player)

def midi_needs(path):
    m=mido.MidiFile(path)
    if m.type not in (0,1) or not 0<m.ticks_per_beat<=32767 or len(m.tracks)>MAX_TRACKS:
        raise ValueError("unsupported SMF")
    pg=[0]*16; bn=[[0,0] for _ in range(16)]; used=defaultdict(set)
    for e in mido.merge_tracks(m.tracks):
        if e.type=="program_change": pg[e.channel]=e.program
        elif e.type=="control_change" and e.control in (0,32):
            bn[e.channel][e.control==32]=e.value
        elif e.type=="note_on" and e.velocity:
            c=e.channel
            bank=128 if c==9 else 128*bn[c][0]+bn[c][1]
            if bank not in (0,128): raise ValueError("unsupported bank")
            used[(bank,pg[c])].add((e.note,e.velocity))
    return used

def signed(v):
    return v if v<32768 else v-65536

def zones(d,group,index,selector):
    hdr=d["Phdr" if group=="P" else "Inst"]; bags=d[group+"bag"]; gens=d[group+"gen"]
    if not 0<=index<len(hdr)-1: raise ValueError("bad preset/instrument index")
    first,last=hdr[index].bag,hdr[index+1].bag
    if not 0<=first<=last<len(bags): raise ValueError("bad bag range")
    globalz={}
    for i in range(first,last):
        a,b=bags[i].gen,bags[i+1].gen
        if not 0<=a<=b<len(gens): raise ValueError("bad generator range")
        local={g.oper:g.amount for g in gens[a:b]}
        if selector not in local:
            if i!=first: raise ValueError("bad global zone")
            globalz=local; continue
        z=globalz.copy(); z.update(local)
        yield i,z

def bounds(p,z,op):
    a=p.get(op,0x7f00); b=z.get(op,0x7f00)
    return max(a&255,b&255),min(a>>8,b>>8)

def combine(p,z,op,default=0):
    return signed(z.get(op,default&65535))+signed(p.get(op,0))

def atten(v):
    return min(256,max(0,round(256*10**(-max(0,min(1440,v))/200))))

def tm(v):
    return 0 if v<=-12000 else min(65535,max(0,round(1000*2**(min(12000,v)/1200))))

def build(sfpath,needs,out=None,limit=MAX_DRAM):
    if not 0<limit<=MAX_DRAM:
        raise ValueError("GF1 bank limit must be 1..%d bytes"%MAX_DRAM)
    waves=[]; waveids={}; records={}; wavsrc=[]; dram=0; layers=0
    with open(sfpath,"rb") as f:
        sf=Sf2File(f); d=sf.raw.pdta; pos=sf.raw.smpl_offset
        f.seek(pos-4); rawlen=struct.unpack("<I",f.read(4))[0]
        if pos+rawlen>os.fstat(f.fileno()).st_size or rawlen%2:
            raise ValueError("bad smpl bounds")
        frames=rawlen//2
        presets={(h.bank,h.preset):i for i,h in enumerate(d["Phdr"][:-1])}
        for (bank,prog),pairs in sorted(needs.items()):
            if bank not in (0,128) or not 0<=prog<=127 or (bank,prog) not in presets:
                raise ValueError("missing requested preset %d:%d"%(bank,prog))
            pi=presets[bank,prog]
            for key,vel in sorted(pairs):
                if not 0<=key<=127 or not 1<=vel<=127: raise ValueError("bad need")
                found=0
                for pidx,p in zones(d,"P",pi,41):
                    for iidx,z in zones(d,"I",p[41],53):
                        lo,hi=bounds(p,z,43); vl,vh=bounds(p,z,44)
                        if not lo<=key<=hi or not vl<=vel<=vh: continue
                        found+=1; ident=(bank,prog,key,pidx,iidx)
                        if ident in records: continue
                        si=z[53]
                        if not 0<=si<len(d["Shdr"])-1: raise ValueError("bad sample index")
                        h=d["Shdr"][si]
                        if h.sample_type!=1: raise ValueError("nonmono/ROM sample unsupported")
                        def off(a,b): return combine(p,z,a)+32768*combine(p,z,b)
                        start=h.start+off(0,4); end=h.end+off(1,12)
                        l0=h.start_loop+off(2,45); l1=h.end_loop+off(3,50)
                        mode=z.get(54,0)&3
                        if mode==2 or not 0<=start<end<=frames or not 0<h.sample_rate<=65535:
                            raise ValueError("unsupported sample bounds/mode")
                        if mode and not start<=l0<l1<=end: raise ValueError("bad loop")
                        if not mode: l0,l1=start,end
                        rawroot=h.original_pitch; root=z.get(58,rawroot)
                        played=z.get(46,key); scale=z.get(56,100)
                        tune=100*combine(p,z,51)+combine(p,z,52)+h.pitch_correction
                        if not 0<=root<=127 or not 0<=played<=127 or scale>1200 or not -32768<=tune<=32767:
                            raise ValueError("bad pitch root/tune")
                        fc=2*round(512*h.sample_rate/44100*2**(((played-root)*scale+tune)/1200))
                        if not 2<=fc<=65534: raise ValueError("GF1 frequency out of range")
                        wi=(start,end,l0,l1,h.sample_rate,rawroot,h.pitch_correction)
                        if wi not in waveids:
                            if len(waves)>=64: raise ValueError("too many waves")
                            waveids[wi]=len(waves)
                            n=end-start
                            if not 0<=rawroot<=255 or not -128<=h.pitch_correction<=127:
                                raise ValueError("bad sample pitch metadata")
                            waves.append((dram,n,l0-start,l1-start,h.sample_rate,rawroot,h.pitch_correction))
                            wavsrc.append((start,n))
                            dram+=(n+2+31)&~31
                        pan=round((max(-500,min(500,combine(p,z,17)))+500)*127/1000)
                        excl=z.get(57,0)
                        if excl>127 or not 0<=vl<=vh<=127: raise ValueError("bad zone")
                        records[ident]=(bank,prog,key,vl,vh,mode,excl,pan,
                                        waveids[wi],fc,atten(combine(p,z,48)),
                                        tm(combine(p,z,33,-12000)),tm(combine(p,z,34,-12000)),
                                        tm(combine(p,z,35,-12000)),tm(combine(p,z,36,-12000)),
                                        atten(combine(p,z,37)),tm(combine(p,z,38,-12000)),
                                        root,0,tune,scale)
                if not found:raise ValueError("unmapped note %d:%d/%d/%d"%(bank,prog,key,vel))
                layers=max(layers,found)
        if not waves or len(records)>256 or dram>limit:
            raise ValueError("GF1 bank bounds exceeded (%d bytes, %d zones)"%(dram,len(records)))
        print("waves=%d zones=%d dram=%d maxlayers=%d"%(len(waves),len(records),dram,layers))
        if out is None:return
        data=bytearray()
        for offset,n,*_ in waves: assert offset%32==0
        for (offset,n,*_), (start,k) in zip(waves,wavsrc):
            assert n==k and len(data)==offset
            f.seek(pos+2*start); raw=f.read(2*n)
            if len(raw)!=2*n: raise ValueError("short sample read")
            data.extend(raw[1::2]); data.extend(b"\0"*((-len(data)-2)%32+2))
        assert len(data)==dram
        blob=HDR.pack(b"GFB1",len(waves),len(records),dram)
        blob+=b"".join(WAVE.pack(*w) for w in waves)
        blob+=b"".join(ZONE.pack(*records[k]) for k in sorted(records))
        blob+=data
        with open(out,"xb") as fp: fp.write(blob)
        print("bank file bytes=%d"%len(blob))

if __name__=="__main__":
    if len(sys.argv) not in (4,5):
        raise SystemExit("usage: packer.py local.sf2 existing.mid out.gfb [ram_bytes]")
    build(sys.argv[1],midi_needs(sys.argv[2]),sys.argv[3],int(sys.argv[4]) if len(sys.argv)==5 else MAX_DRAM)
