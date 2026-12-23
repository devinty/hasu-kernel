"""POSIX, independent processes. Each worker opens its own connection."""
import ctypes as c
import json
import os
from pathlib import Path
import sqlite3
import sys
import tempfile
from client import Handle, Ptr, library

if not __debug__:
    raise RuntimeError("Assertions are required")
lib = library(sys.argv[1])


def race(path, operations):
    ready, signal = os.pipe()
    start, release = os.pipe()
    workers = []
    for name, request in operations:
        child = os.fork()
        if child:
            workers.append(child)
            continue
        os.close(ready)
        os.close(release)
        try:
            with Handle(lib, path) as call:
                args = request.copy()
                if name == "study.replace":
                    args["token"] = call("study.read", id=args["id"])["token"]
                if name == "review.rate":
                    args["token"] = call("review.read", row=args["row"])["token"]
                os.write(signal, b"1")
                os.close(signal)
                if os.read(start, 1) != b"1":
                    os._exit(99)
                try:
                    call(name, **args)
                    status = 0
                except RuntimeError as error:
                    status = error.args[1]
            os._exit(status)
        except BaseException:
            os._exit(98)
    os.close(start)
    os.close(signal)
    arrivals = [os.read(ready, 1) for _ in workers]
    os.close(ready)
    os.write(release, b"1"*len(workers))
    os.close(release)
    statuses = [os.waitstatus_to_exitcode(os.waitpid(child, 0)[1]) for child in workers]
    assert all(arrivals) and sorted(statuses) == [0, 6], (operations, statuses)
    return statuses.index(0)


with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)/"race.sqlite"
    with Handle(lib, path) as call:
        call("question.import", questions=[dict(prompt=str(i), type="fill", answer="x") for i in range(5)])
        call("study.create", id="s", rows=[1])
        for _ in range(3):
            call("exam.practice", rows=[1])
    winner = race(path, [("question.patch", dict(row=1, revision=1, fields=dict(topic=v))) for v in ("A","B")])
    with Handle(lib, path) as call:
        item = call("question.detail", row=1)
        assert item["revision"] == 2 and item["question"]["topic"] == ("A","B")[winner]
    winner = race(path, [("question.patch", dict(row=2, revision=1, fields=dict(topic="A"))),
                         ("question.delete", dict(row=2, revision=1))])
    with Handle(lib, path) as call:
        item = call("question.detail",row=2)
        assert item["deleted"] == bool(winner) and item["revision"] == 2
    race(path, [("question.delete", dict(row=3, revision=1)), ("question.restore",dict(row=3,revision=1))])
    with Handle(lib, path) as call:
        assert call("question.detail",row=3)["deleted"]
    winner = race(path, [("study.replace",dict(id="s",rows=[v])) for v in (4,5)])
    with Handle(lib, path) as call:
        assert call("study.read",id="s")["rows"] == [4+winner]
    winner = race(path, [("review.rate",dict(row=1,now=0,rating=v)) for v in ("Again","Good")])
    with Handle(lib, path) as call:
        assert call("review.read",row=1)["schedule"]["due"] == (600000,86400000)[winner]
    draft = dict(session=1,position=0,revision=0,elapsedMs=1,responses=[{}])
    winner = race(path, [("exam.checkpoint",dict(draft,elapsedMs=v)) for v in (1,2)])
    with Handle(lib,path) as call:
        assert call("exam.resume",session=1)["draft"]["elapsedMs"] == 1+winner
    winner = race(path, [("exam.finish",dict(session=1,revision=1)),
                         ("exam.checkpoint",dict(draft,revision=1,elapsedMs=3))])
    with Handle(lib,path) as call:
        assert call("exam.result",session=1)["completed"] == (winner == 0)
        if winner:
            assert call("exam.resume",session=1)["revision"] == 2
    winner = race(path, [("exam.complete",dict(session=2,responses=[dict(selection=[v])])) for v in ("x","y")])
    with Handle(lib,path) as call:
        assert call("exam.review",session=2)["result"]["correct"] == 1-winner
        assert call("workspace.health")["healthy"]
    print("Eight paired writer races passed with persisted outcome checks")

    db = sqlite3.connect(path)
    db.execute("PRAGMA journal_mode=WAL")
    db.close()
    # Block inside a writer's final callback. Other handles were already
    # opened before BEGIN IMMEDIATE to avoid serialization at open.
    with Handle(lib,path) as reader, Handle(lib,path) as writer, Handle(lib,":memory:") as utility:
        checked = []

        @c.CFUNCTYPE(c.c_int32, Ptr, c.c_uint64, c.c_uint64)
        def observe(_, done, total):
            if done and done == total:
                checked.append(reader("workspace.summary")["questionCount"])
                utility("workspace.backup",path=str(path),directory=str(path.parent/"copy"))
            return 0

        result = Ptr()
        count = reader("workspace.summary")["questionCount"]
        status = lib.hasu_call(writer.ptr,b"question.import",json.dumps([dict(prompt="new")]*10).encode(),
                               observe,None,c.byref(result),None)
        lib.hasu_free(result)
        assert status == 0 and checked == [count]
        assert reader("workspace.summary")["questionCount"] == count+10
    with Handle(lib,path.parent/"copy"/"workspace.sqlite") as restored:
        assert restored("workspace.summary")["questionCount"] == count
        assert restored("workspace.health")["healthy"]
    print("Reader and snapshot backup excluded uncommitted imports")
