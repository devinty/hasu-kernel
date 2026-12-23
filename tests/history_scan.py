"""Measure the ordering query separately from JSON validation. Synthetic rows only."""
import sqlite3
import statistics
import sys
import tempfile
from pathlib import Path
from time import perf_counter
from client import Handle,library

lib=library(sys.argv[1])
with tempfile.TemporaryDirectory() as folder:
    path=Path(folder)/"bank.sqlite"
    with Handle(lib,path) as h:
        h("question.import",questions=[dict(prompt=str(i),choices=["abc","def"],correct=1) for i in range(30)])
        h("exam.start",count=30)
        h("exam.complete",session=1,responses=[dict(selection=[0])]*30)
    db=sqlite3.connect(path)
    # Duplicate one submitted fixture at distinct completion positions to
    # isolate sort cost. Do not include fixture synthesis in the timings.
    db.execute("""WITH RECURSIVE n(i) AS (SELECT 2 UNION ALL SELECT i+1 FROM n WHERE i<3000)
                  INSERT INTO session(snapshot,result,responses,completion_order)
                  SELECT snapshot,result,responses,3002-i FROM session,n WHERE session.id=1""")
    db.commit()
    prefix="SELECT id,result,responses,snapshot FROM session WHERE result IS NOT NULL "
    queries=[prefix+clause+"ORDER BY completion_order" for clause in
             ("", "AND completion_order IS NOT NULL AND typeof(completion_order)='integer' AND completion_order>0 ")]
    samples=[[],[]]
    for index,q in enumerate(queries):
        print(index,[row[3] for row in db.execute("EXPLAIN QUERY PLAN "+q)])
    for j in range(12):
        index=j%2
        start=perf_counter()
        ids=[row[0] for row in db.execute(queries[index])]
        samples[index].append(round(1000*(perf_counter()-start),3))
        assert ids==[1]+list(range(3000,1,-1))
    print("SQL medians excluding warmup",*[statistics.median(times[1:]) for times in samples])
    db.close()
    libraries=[library(binary) for binary in sys.argv[1:]]
    times=[[] for binary in libraries]
    for run in range(6):
        for index,build in enumerate(libraries):
            with Handle(build,path) as h:
                start=perf_counter()
                report=h("learning.evidence")
                times[index].append(round(1000*(perf_counter()-start),3))
                assert report["graded"]==90000 and report["uniqueGraded"]==30 and report["wrong"]==90000
    for costs in times:
        print("Validated evidence ms",costs,"median excluding warmup",statistics.median(costs[1:]))
