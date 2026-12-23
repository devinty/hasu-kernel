"""Reproducible Linux ABI workloads. No internal APIs, real banks or network."""
from client import Handle, Ptr, library
import ctypes as c
from pathlib import Path
from time import perf_counter_ns
from statistics import median
import json
import math
import os
import sqlite3
import subprocess
import sys
import tempfile

lib = library(sys.argv[1])
metrics = {}


def memory(name="VmRSS"):
    with open("/proc/self/status") as source:
        return next(int(row.split()[1]) for row in source if row.startswith(name+":"))


def record(i, workload):
    prompt = f"Packet {i} route %_ /src/bin 2001:db8::{i%100}"
    item = dict(id=i, prompt=prompt, choices=["allow","reject"], correct=i%2,
                exam="Test", section=str(i%8), topic=str(i%32))
    if workload=="duplicate":
        item["prompt"] = f"Prompt {i%128}"
    elif workload=="long":
        item["explanation"] = "trace /tmp/example TCP port 80\n" * 300
    elif workload=="unicode":
        item["prompt"] += " Straße Καλημέρα 試験"
    elif workload=="unresolved" and i%10:
        del item["correct"]
    elif workload=="sparse":
        item["section"]="rare" if i%1000==0 else "common"
    return item


def invoke(handle, operation, data, callback=None):
    raw=c.c_void_p()
    start=perf_counter_ns()
    status=lib.hasu_call(handle.ptr,operation.encode(),data,callback,None,c.byref(raw),None)
    elapsed=(perf_counter_ns()-start)/1e6
    try:
        payload=c.string_at(raw) if raw.value else b""
    finally:
        lib.hasu_free(raw)
    return status, elapsed, payload


def bench(handle, operation, request, samples=1):
    wire=json.dumps(request).encode()
    observations=[]
    for _ in range(samples):
        status,elapsed,output=invoke(handle,operation,wire)
        if status:
            raise RuntimeError(operation,status)
        observations.append(elapsed)
    result=dict(n=samples,medianMs=round(median(observations),3),maxMs=round(max(observations),3),
                responseBytes=len(output))
    if samples>=40:
        result["p95Ms"]=round(sorted(observations)[math.ceil(samples*.95)-1],3)
    metrics[operation]=result
    return json.loads(output)


def create(handle, count, workload):
    metrics["idleKiB"]=memory()
    wire=b"["+b",".join(json.dumps(record(i,workload),ensure_ascii=False).encode() for i in range(count))+b"]"
    phases={"request":memory()}
    calls=0

    @c.CFUNCTYPE(c.c_int32,Ptr,c.c_uint64,c.c_uint64)
    def sample(_,done,total):
        nonlocal calls
        calls+=1
        if total==0 and calls%128==0:
            phases["parseOrDiscover"]=max(memory(),phases.get("parseOrDiscover",0))
        if total and done==0:
            phases["collected"]=memory()
        if total and done and (done==total or done%2000==0):
            phases["projectionOrInsert"]=max(memory(),phases.get("projectionOrInsert",0))
        return 0

    status,ms,result=invoke(handle,"question.import",wire,sample)
    assert status==0 and json.loads(result)["added"]==count
    phases["returned"]=memory()
    metrics.update(importMs=round(ms,3), rowsPerSecond=round(count*1000/ms), inputBytes=len(wire),
                   sampledKiB=phases, callbacks=calls)


def history(handle,count,settings):
    sessions,width,pool,move,hide=settings
    assert width<=pool<=count
    for i in range(sessions):
        if move and i and i%move==0:
            revision=handle("question.detail",row=1)["revision"]
            handle("question.patch",row=1,revision=revision,fields=dict(topic=f"move{i}"))
        rows=[1+(i*width+j)%pool for j in range(width)]
        session=handle("exam.practice",rows=rows)["session"]
        handle("exam.complete",session=session,responses=[dict(selection=[(i+j)%2]) for j in range(width)])
    if hide:
        selection=[dict(row=row,revision=1) for row in range(hide,count+1,hide) if row>1]
        for i in range(0,len(selection),1000):
            handle("question.bulkApply",action="delete",rows=selection[i:i+1000])
    data=bench(handle,"learning.evidence",{})
    assert data["graded"]==sessions*width and data["uniqueGraded"]==min(sessions*width,pool)
    bench(handle,"learning.hierarchy",dict(now=0))
    bench(handle,"learning.recommend",dict(now=0))
    bench(handle,"learning.plan",dict(now=0))
    bench(handle,"exam.start",dict(count=30,adaptive=True))


def cancel(handle):
    calls=0
    at=0

    @c.CFUNCTYPE(c.c_int32,Ptr,c.c_uint64,c.c_uint64)
    def stop(_,done,total):
        nonlocal calls,at
        calls+=1
        if calls==5:
            at=perf_counter_ns()
            return 1
        return 0

    status,ms,out=invoke(handle,"question.query",b'{"search":"no-such-item","contains":true}',stop)
    end=perf_counter_ns()
    assert status==3 and not out and at
    metrics.update(cancelCalls=calls,cancelMs=round((end-at)/1e6,3),scanMs=round(ms,3))


def run(path,phase,workload,count,settings):
    start=perf_counter_ns()
    with Handle(lib,path) as h:
        metrics["openMs"]=round((perf_counter_ns()-start)/1e6,3)
        if phase=="create":
            create(h,count,workload)
        elif phase=="history":
            history(h,count,settings)
        elif phase=="query":
            bench(h,"question.summaries",{},40)
            bench(h,"question.detail",dict(row=1),40)
            bench(h,"question.query",dict(search="absent",scope="all",contains=True))
            bench(h,"question.facets",dict(by="topic",eligible=True))
            bench(h,"exam.start",dict(count=30),40)
            bench(h,"exam.draw",dict(settings=dict(count=30),seed=8))
            bench(h,"exam.maximum",dict(settings=dict(count=30,groups=[{}]*8)))
            bench(h,"exam.complete",dict(session=1,responses=[{}]*30))
            bench(h,"exam.review",dict(session=1))
            bench(h,"review.workload",dict(now=0))
            cancel(h)
        elif phase=="backup":
            bench(h,"workspace.backup",dict(path=path,directory=path+".copy"))
        elif phase=="audit":
            bench(h,"workspace.health",{})
        elif phase=="duplicates":
            result=bench(h,"question.duplicates",dict(limit=128))
            assert len(result["groups"])==128
            bench(h,"learning.equivalence",dict(now=0))
        elif phase=="sparse":
            bench(h,"exam.maximumPreview",dict(settings=dict(count=60,groups=[{},dict(section="rare")])))
        elif phase=="revisions":
            for rev in range(1,1001):
                h("question.patch",row=1,revision=rev,fields=dict(topic=str(rev)))
            bench(h,"question.revisions",dict(row=1))
        elif phase=="unicode":
            result=bench(h,"question.query",dict(search="STRASSE",contains=True))
            assert len(result["items"])==100
            metrics["unicodeMatch"]=metrics.pop("question.query")
            bench(h,"question.query",dict(search="nonexistent",contains=True))
        elif phase=="long":
            bench(h,"question.browse",{})
            bench(h,"question.summaries",{})
        elif phase=="unresolved":
            bench(h,"question.summaries",dict(eligible=True))
            bench(h,"exam.start",dict(count=30))
    metrics.update(peakKiB=memory("VmHWM"),dbBytes=os.path.getsize(path))
    print(json.dumps(metrics))


if __name__=="__main__":
    if len(sys.argv)>2:
        run(sys.argv[2],sys.argv[3],sys.argv[4],int(sys.argv[5]),json.loads(sys.argv[6]))
    else:
        workloads=[("uniform",100000,["query","audit","backup"]),("duplicate",100000,["duplicates"]),
                   ("sparse",100000,["sparse"]),("unicode",10000,["unicode"]),
                   ("long",1000,["long"]),("unresolved",10000,["unresolved"]),
                   ("uniform",1000,["revisions"])]
        runs=[(kind,n,phases,[]) for kind,n,phases in workloads]
        for n,settings in [(1000,[100,1,1,0,0]),(10000,[1000,1,1,0,0]),
                           (10000,[1000,30,300,100,10]),(10000,[1000,30,10000,0,0])]:
            runs.append(("uniform",n,["history"],settings))
        for kind,n,phases,settings in runs:
            with tempfile.TemporaryDirectory() as folder:
                path=str(Path(folder)/"fixture.db")
                for phase in ["create",*phases]:
                    cmd=[sys.executable,"-B",__file__,sys.argv[1],path,phase,kind,str(n),json.dumps(settings)]
                    result=json.loads(subprocess.check_output(cmd))
                    print(json.dumps(dict(kind=kind,n=n,settings=settings,phase=phase,**result)),flush=True)
                if n==100000 and kind=="uniform":
                    db=sqlite3.connect(path)
                    for query in ["SELECT id,projection FROM question WHERE deleted=0 AND id>50000 ORDER BY id LIMIT 101",
                                  "SELECT id FROM question WHERE deleted=0 AND prompt LIKE 'Packet 23%'",
                                  "SELECT id,result,responses,snapshot FROM session WHERE result IS NOT NULL "
                                  "AND completion_order IS NOT NULL AND typeof(completion_order)='integer' "
                                  "AND completion_order>0 ORDER BY completion_order"]:
                        print(json.dumps(dict(query=query,plan=db.execute("EXPLAIN QUERY PLAN "+query).fetchall())))
                    db.close()
