"""Pass candidate and schema 1, 2 and 3 shared-library paths, in that order."""
from client import Handle, library
from pathlib import Path
import sqlite3
import sys
import tempfile
import time

candidate=library(sys.argv[1])
for schema,binary in enumerate(sys.argv[2:],1):
    legacy=library(binary)
    with tempfile.TemporaryDirectory() as tmp:
        path=Path(tmp)/"migration.sqlite"
        with Handle(legacy,path) as old:
            old("question.import",questions=[dict(id=i,prompt=str(i),type="fill",answer="x")
                                              for i in range(10000)])
            history=old("question.export")
        db=sqlite3.connect(path)
        assert db.execute("PRAGMA user_version").fetchone()[0]==schema
        db.close()
        before=path.stat().st_size
        start=time.perf_counter_ns()
        with Handle(candidate,path) as h:
            ms=(time.perf_counter_ns()-start)/1e6
            assert h("question.export")==history
            assert h("workspace.summary")["questionCount"]==10000
        print(schema,round(ms,3),before,path.stat().st_size)
