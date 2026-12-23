"""Linux fault injection using the same dynamically linked SQLite as Kernel."""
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
candidate = library(sys.argv[1])
sql = c.CDLL("libsqlite3.so.0")
sql.sqlite3_commit_hook.argtypes = [Ptr, Ptr, Ptr]
sql.sqlite3_auto_extension.argtypes = [Ptr]
sql.sqlite3_exec.argtypes = [Ptr, c.c_char_p, Ptr, Ptr, Ptr]


def child_check(action):
    pid = os.fork()
    if not pid:
        try:
            action()
        except BaseException:
            import traceback
            traceback.print_exc()
            os._exit(2)
        os._exit(1)
    assert os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]) == 42


@c.CFUNCTYPE(c.c_int, Ptr)
def terminate(_):
    os._exit(42)


@c.CFUNCTYPE(c.c_int, Ptr)
def veto(_):
    return 1


def install(hook, armed):
    @c.CFUNCTYPE(c.c_int, Ptr)
    def guarded(ctx):
        return hook(ctx) if armed[0] else 0

    @c.CFUNCTYPE(c.c_int, Ptr, Ptr, Ptr)
    def extension(db, _, api):
        sql.sqlite3_commit_hook(db, guarded, None)
        return 0
    assert sql.sqlite3_auto_extension(extension) == 0
    return extension


def interrupt(path, op=None, request=None):
    armed = [not op]
    callback = install(terminate, armed)
    with Handle(candidate, path) as h:
        if op:
            armed[0] = True
            h(op, **request)


def check(path, version=4):
    db = sqlite3.connect(path)
    try:
        assert db.execute("PRAGMA integrity_check").fetchall() == [("ok",)]
        assert not db.execute("PRAGMA foreign_key_check").fetchall()
        assert db.execute("PRAGMA user_version").fetchone()[0] == version
    finally:
        db.close()


def copy_fault(path, destination, fail):
    @c.CFUNCTYPE(c.c_int, Ptr, Ptr, Ptr)
    def fill(db, _, api):
        return sql.sqlite3_exec(db, b"PRAGMA max_page_count=1", None, None, None)

    @c.CFUNCTYPE(c.c_int32, Ptr, c.c_uint64, c.c_uint64)
    def stop(_, done, total):
        if 0 < done < total:
            os._exit(42)
        return 0

    with Handle(candidate, ":memory:") as h:
        if fail:
            assert sql.sqlite3_auto_extension(fill) == 0
        output = Ptr()
        request = json.dumps(dict(path=str(path), directory=str(destination))).encode()
        status = candidate.hasu_call(h.ptr, b"workspace.backup", request, None if fail else stop,
                                     None, c.byref(output), None)
        if fail and status == 2 and not output.value:
            os._exit(42)


def refuse_finish(path):
    armed = [False]
    callback = install(veto, armed)
    with Handle(candidate, path) as h:
        armed[0] = True
        try:
            h("exam.finish", session=1, revision=1)
        except RuntimeError as error:
            assert error.args[1] == 2
            assert h("exam.resume", session=1)["revision"] == 1
            os._exit(42)


with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    path = root / "学習.sqlite"
    with Handle(candidate, path) as h:
        h("question.import", questions=[dict(prompt=str(i), type="fill", answer="x", data="z"*8192)
                                        for i in range(160)])
        h("study.create", id="survivor", rows=[2, 1])
        h("exam.practice", rows=[1])
    draft = dict(session=1, revision=0, position=0, elapsedMs=1, responses=[dict(selection=["x"])])
    for op, request in [
        ("question.import", dict(prompt="other")),
        ("question.bulkApply", dict(action="delete", rows=[dict(row=1, revision=1)])),
        ("exam.checkpoint", draft),
        ("exam.complete", dict(session=1, responses=[{}])),
    ]:
        child_check(lambda: interrupt(path, op, request))
        check(path)
        with Handle(candidate, path) as h:
            assert h("question.detail", row=1)["revision"] == 1
            assert h("workspace.summary")["questionCount"] == 160
            assert h("study.get", id="survivor")["rows"] == [2, 1]
            assert h("exam.resume", session=1)["revision"] == 0
    with Handle(candidate, path) as h:
        h("exam.checkpoint", **draft)
    child_check(lambda: interrupt(path, "exam.finish", dict(session=1, revision=1)))
    child_check(lambda: refuse_finish(path))
    with Handle(candidate, path) as h:
        assert h("exam.finish", session=1, revision=1)["correct"] == 1
        assert h("workspace.health")["healthy"]
    for fail in (False, True):
        destination = root / ("full" if fail else "interrupted")
        child_check(lambda: copy_fault(path, destination, fail))
        assert not (destination / "workspace.sqlite").exists()
        check(path)
    print("Precommit exits, failed finish, interrupted copy and SQLite page limit passed")

    for historical in sys.argv[2:]:
        old = library(historical)
        source = root / ("old-" + str(len(list(root.iterdir()))))
        with Handle(old, source) as h:
            h("question.import", prompt="original", type="fill", answer="old")
            before = h("question.export")
        db = sqlite3.connect(source)
        version = db.execute("PRAGMA user_version").fetchone()[0]
        db.close()
        assert version in (1,2,3)
        child_check(lambda: interrupt(source))
        check(source, version)
        with Handle(old, source) as h:
            assert h("question.export") == before
        with Handle(candidate, source) as h:
            assert h("question.export") == before
        check(source)
        print("Interrupted schema", version, "migration and successful retry passed")

with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    path = root / "bank.sqlite"
    with Handle(candidate, path) as h:
        h("question.import", prompt="fixture", type="fill", answer="ok")
    with Handle(candidate, ":memory:") as utility:
        for symlink in (False, True):
            destination = root / ("link" if symlink else "collision")
            sentinel = root / "sentinel"
            sentinel.write_bytes(b"preserve")
            final = destination / "workspace.sqlite"

            @c.CFUNCTYPE(c.c_int32, Ptr, c.c_uint64, c.c_uint64)
            def occupy(_, done, total):
                if total and done == total:
                    if symlink:
                        final.symlink_to(sentinel)
                    else:
                        final.write_bytes(b"preserve")
                return 0

            output = Ptr()
            request = json.dumps(dict(path=str(path), directory=str(destination))).encode()
            status = candidate.hasu_call(utility.ptr, b"workspace.backup", request, occupy,
                                         None, c.byref(output), None)
            assert status == 6 and not output.value
            assert final.is_symlink() == symlink and final.read_bytes() == b"preserve"
            assert sentinel.read_bytes() == b"preserve"
            assert not (destination / "incomplete.sqlite").exists()
        locked = root / "locked"
        locked.mkdir(mode=0o500)
        try:
            if os.geteuid() != 0:
                try:
                    utility("workspace.backup", path=str(path), directory=str(locked / "child"))
                    raise AssertionError("backup unexpectedly published")
                except RuntimeError as error:
                    assert error.args[1] == 2
        finally:
            locked.chmod(0o700)
    check(path)
    print("Publication collisions and permissions passed")
