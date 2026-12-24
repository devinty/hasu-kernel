"""Linux ABI matrix. Pass candidate then schema 1, 2, 3, 4 libraries."""
import ctypes as c
import json
import os
from pathlib import Path
import sqlite3
import sys
import tempfile
from client import Handle, Ptr, library

if not __debug__ or len(sys.argv) != 6:
    raise RuntimeError(__doc__)
candidate, *older = map(library, sys.argv[1:])


def cancel(h, op, condition, **request):
    @c.CFUNCTYPE(c.c_int32, Ptr, c.c_uint64, c.c_uint64)
    def stop(_, done, total):
        return int(condition(done, total))

    response, error = Ptr(), Ptr()
    status = candidate.hasu_call(h.ptr, op.encode(), json.dumps(request).encode(),
                                 stop, None, c.byref(response), c.byref(error))
    assert status == 3 and not response.value and error.value
    if op != "workspace.backup":
        assert json.loads(c.string_at(error))["status"] == "Cancelled"
    candidate.hasu_free(error)


def expect_failure(h, op, code, **request):
    try:
        h(op, **request)
    except RuntimeError as e:
        assert e.args == (op, code), e.args
    else:
        raise AssertionError(op)


def history(path):
    db = sqlite3.connect(path)
    try:
        assert db.execute("pragma integrity_check").fetchall() == [("ok",)]
        assert not db.execute("pragma foreign_key_check").fetchall()
        return [db.execute("select " + query).fetchall() for query in (
            "id,payload,projection,context from question order by id",
            "id,snapshot,result,responses from session order by id",
            "* from profile", "* from review", "* from concept")]
    finally:
        db.close()


with tempfile.TemporaryDirectory() as folder, Handle(candidate, ":memory:") as h:
    root = Path(folder)
    path = root / "学習.sqlite"

    def probe(**kw):
        return h("workspace.preflight", path=str(path), **kw)["status"]

    assert probe() == "NewWorkspace" and not list(root.iterdir())
    for content in (b"", b"SQLite format 3", b"!"*4096):
        path.write_bytes(content)
        assert probe() == "CorruptedWorkspace" and path.read_bytes() == content
    path.unlink()
    for schema, previous in enumerate(older, 1):
        with Handle(previous, path) as old:
            old("question.import", questions=[dict(id=2**54+i, prompt=f"合 {i}", type="fill",
                                                  answer="a", extra=["ß", i]) for i in range(5)])
            old("exam.start", count=3)
            old("exam.complete", session=1, responses=[dict(selection=["a"]), dict(selection=["b"]), {}])
            bank = old("question.export")
        original = path.read_bytes()
        records = history(path)
        request = dict(path=str(path))
        for _ in range(3):
            assert probe() == ("Compatible" if schema == 4 else "MigrationRequired")
        decision = h("workspace.preflight", **request, deep=True,
                     previous=dict(minReadable=1, maxReadable=schema))
        assert decision["verified"] and decision["previousCanRead"]
        assert decision["rollbackRequiresRestore"] == (schema < 4)
        assert probe(requiredFlags=["future"]) == "UnsupportedFeature"
        assert probe(requiredBytes=2**63) == "InsufficientStorage"
        path.chmod(0o400)
        if os.geteuid():
            assert probe() == "ReadOnly"
        path.chmod(0o600)
        assert original == path.read_bytes()
        backup = root / f"backup{schema}"
        h("workspace.backup", **request, directory=str(backup))
        source = dict(path=str(backup/"workspace.sqlite"))
        assert h("workspace.verifyBackup", **source)["metadata"]["schema"] == schema
        dest = root / f"dest{schema}"
        h("workspace.restore", **source, directory=str(dest))
        assert history(dest/"workspace.sqlite") == records
        with Handle(previous, dest/"workspace.sqlite") as restored:
            assert restored("question.export") == bank
        if schema < 4:
            for stage in range(5):
                cancel(h, "workspace.migrate", lambda d,t: t == 4 and d == stage, **request)
                assert original == path.read_bytes()
        report = h("workspace.migrate", **request)
        assert report["steps"] == list(range(schema+1, 5))
        assert report["verified"] and report["preserved"]["question"] == 5
        assert history(path) == records
        for binary in (candidate, older[-1], candidate):
            with Handle(binary, path) as db:
                assert db("question.export") == bank
        if schema < 4:
            path.unlink()

    with Handle(candidate, path) as db:
        db("question.import", questions=[dict(prompt=str(i), type="fill", answer="b", extra="z"*8192)
                                         for i in range(200)])
    for mode in ("delete", "wal"):
        db = sqlite3.connect(path)
        db.execute("pragma journal_mode="+mode)
        for lock in ("immediate", "exclusive"):
            db.execute("begin "+lock)
            assert probe() == "WorkspaceBusy"
            db.rollback()
            assert probe() == "Compatible"
        db.close()
    for condition in (lambda d,t: not t, lambda d,t: 0 < d < t, lambda d,t: d == t and t > 0):
        cancel(h, "workspace.backup", condition, **request, directory=str(root/"cancel"))
        assert not (root/"cancel").exists()
    snapshot = root/"snapshot"
    h("workspace.backup", **request, directory=str(snapshot))
    source = dict(path=str(snapshot/"workspace.sqlite"))
    interrupted = root/"interrupted"
    pid = os.fork()
    if not pid:
        with Handle(candidate, ":memory:") as child:
            cancel(child, "workspace.restore", lambda d,t: os._exit(42) if 0 < d < t else False,
                   **source, directory=str(interrupted))
        os._exit(1)
    assert os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]) == 42
    assert not (interrupted/"workspace.sqlite").exists()
    assert h("workspace.verifyBackup", **source)["verified"]
    expect_failure(h, "workspace.restore", 6, **source, directory=str(snapshot))
    expect_failure(h, "workspace.restore", 2, **source, directory=str(root/"missing"/"child"))
    damaged = root/"damaged"
    h("workspace.restore", **source, directory=str(damaged))
    file = damaged/"workspace.sqlite"
    db = sqlite3.connect(file)
    page = db.execute("select rootpage from sqlite_schema where name='question_prompt'").fetchone()[0]
    size = db.execute("pragma page_size").fetchone()[0]
    db.close()
    with file.open("r+b") as stream:
        stream.seek((page-1)*size)
        stream.write(bytes(size))
    assert h("workspace.preflight", path=str(file), deep=True)["status"] == "CorruptedWorkspace"
    expect_failure(h, "workspace.backup", 2, path=str(file), directory=str(root/"rejected"))
    assert not (root/"rejected"/"workspace.sqlite").exists()
    (snapshot/"manifest.json").write_text("{}")
    expect_failure(h, "workspace.restore", 2, **source, directory=str(root/"bad"))
    assert not (root/"bad").exists()
    for sql, expected in (("pragma user_version=999","NewerSchemaUnsupported"),
                          ("pragma user_version=0","OlderSchemaUnsupported"),
                          ("pragma application_id=0","InvalidWorkspace"),
                          ("drop table review","InvalidWorkspace"),
                          ("alter table question drop column context","InvalidWorkspace")):
        db = sqlite3.connect(path)
        db.execute("begin")
        db.execute(sql)
        db.commit()
        db.close()
        assert probe() == expected
        path.unlink()
        with Handle(candidate, path):
            pass
print("Update, interruption, cancellation, compatibility and rollback matrix passed")
