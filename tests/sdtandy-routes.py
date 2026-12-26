"""Compact Tandy queue route/ownership tests, no hardware or audio.
Pass an existing authorized isolated MIDI fixture; helpers are argv-only stubs.
"""
import json
import os
import pathlib
import shutil
import signal
import subprocess
import sys
import tempfile
import time

repo=pathlib.Path(__file__).resolve().parents[1]
fixture=pathlib.Path(sys.argv[1]).resolve()
assert fixture.is_file()
routes={
    't':(['--reference','--focus'],['--tandy-ex','--reference','--focus']),
    'r':(['--reference'],['--tandy-ex','--reference']),
    'd':([],['--tandy-ex']), 'c':(['--chamber'],['--tandy-ex','--chamber']),
    'e':(['--stage'],['--tandy-ex','--stage']),
    'x':(['--tandy-twin'],['--tandy-twin']),
    'u':(['--tandy-twin','--reference'],['--tandy-twin','--reference']),
    'h':(['--tandy-twin','--chamber'],['--tandy-twin','--chamber']),
    'y':(['--tandy-twin','--stage'],['--tandy-twin','--stage']),
}
with tempfile.TemporaryDirectory() as temp:
    d=pathlib.Path(temp); app=d/'sdtandy'; bindir=d/'bin'; bindir.mkdir(); files=d/'files'; files.mkdir(); log=d/'argv.jsonl'
    stub=d/'machine.h'
    stub.write_text('''#include <sys/utsname.h>\n#include <stdlib.h>\n#include <string.h>\nstatic int test_uname(struct utsname *u){strcpy(u->machine,getenv("TEST_MACHINE"));return 0;}\n#define uname test_uname\n''')
    subprocess.run(['gcc','-std=gnu99','-Os','-Wall','-Wextra','-DSD_EPT_NAMES',f'-DSD_BIN="{bindir}/"','-include',str(stub),str(repo/'sdtandy.c'),'-o',str(app)],check=True)
    helper=bindir/'focusmid';helper.write_text('''#!/usr/bin/env python3
import json,os,sys,time
with open(os.environ['ROUTE_LOG'],'a') as f: f.write(json.dumps(sys.argv[1:])+'\\n')
if sys.argv[-1]=='bad.mid': sys.exit(2)
if sys.argv[-1]=='cancel.mid': time.sleep(20)
''');helper.chmod(0o755)
    env=dict(os.environ,TEST_MACHINE='ibmpc i8086',ROUTE_LOG=str(log))
    shutil.copyfile(fixture,files/'p001.mid')
    def entries():return [x.name for x in files.iterdir() if x.suffix.lower()=='.mid']
    def pick(name,key):return 'l\n'+str(entries().index(name)+1)+'\n'+key+'\n'
    def call(keys,machine='ibmpc i8086'):
        log.write_text('');p=subprocess.run([str(app)],cwd=files,input=keys,text=True,capture_output=True,env=dict(env,TEST_MACHINE=machine),check=True,timeout=30)
        return p.stdout,[json.loads(x) for x in log.read_text().splitlines()]
    for key,(check,play) in routes.items():
        out,args=call(pick('p001.mid',key)+'\nq\n')
        assert args==[['--check',*check,'p001.mid'],[*play,'p001.mid']],(key,args)
        assert 'Added to queue.' in out and 'Playback complete.' in out
    print('Nine exact single/twin Focus/Reference/Default/Chamber/Stage check & play argv routes passed.')
    (files/'bad.mid').write_bytes(b'Not a MIDI header.\n')
    out,args=call(pick('p001.mid','t')+pick('p001.mid','r')+pick('p001.mid','t')+pick('bad.mid','t')+pick('p001.mid','')+pick('p001.mid','f')+pick('p001.mid','s')+'q\n')
    assert out.count('Added to queue.')==2 and out.count('Selected existing track.')==1
    assert 'MIDI validation failed; queue unchanged.' in out and out.count('Returned to queue (unchanged).')==3
    assert len(args)==4 and all(a[0]=='--check' for a in args)
    out,args=call(pick('p001.mid','')+'q\n',machine='pc-98 i8086'); assert not args and 'Empty queue.' in out
    print('Malformed admission, duplicate selection, cancellation, unsupported devices and machine exclusion passed.')
    (files/'cancel.mid').write_bytes(fixture.read_bytes()); log.write_text('')
    proc=subprocess.Popen([str(app)],cwd=files,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,env=env)
    try:
        proc.stdin.write(pick('cancel.mid','t'));proc.stdin.flush()
        deadline=time.monotonic()+5
        while time.monotonic()<deadline and not log.read_text():time.sleep(.025)
        assert log.read_text();os.kill(proc.pid,signal.SIGINT)
        proc.stdin.write('q\n');proc.stdin.flush();out,err=proc.communicate(timeout=5)
        assert proc.returncode==0 and 'MIDI validation failed; queue unchanged.' in out and 'Added to queue.' not in out,(out,err)
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:proc.wait(3)
            except subprocess.TimeoutExpired:proc.kill();proc.wait()
    print('Signal cancellation retires in-flight validator without queue admission.')
    for name in ('a.mid','b.mid','c.mid','d.mid'):shutil.copyfile(fixture,files/name)
    order=[(n,k) for n in ('a.mid','b.mid','c.mid','d.mid') for k in routes]
    out,args=call(''.join(pick(n,k) for n,k in order)+pick(*order[0])+'q\n')
    assert out.count('Added to queue.')==32 and out.count('Queue full (32 tracks).')==4 and out.count('Selected existing track.')==1
    assert len(args)==37 and all(a[0]=='--check' for a in args)
    print('32-entry queue capacity, overflow closure and duplicate selection passed.')
