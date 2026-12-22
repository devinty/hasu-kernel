"""Run against shared libraries from e7278a1, 6ff12c5, 24ce484, d88ea14 and the refinement candidate, in that order."""
import ctypes as c
import json
import os
from pathlib import Path
import sqlite3
import sys
import tempfile

Ptr = c.c_void_p


def library(path):
    lib = c.CDLL(path)
    lib.hasu_open.argtypes = [c.c_char_p, c.POINTER(Ptr), Ptr]
    lib.hasu_call.argtypes = [Ptr, c.c_char_p, c.c_char_p, Ptr, Ptr, c.POINTER(Ptr), Ptr]
    lib.hasu_free.argtypes = lib.hasu_close.argtypes = [Ptr]
    lib.hasu_free.restype = lib.hasu_close.restype = None
    assert lib.hasu_abi_version() == 1
    return lib


class Handle:
    def __init__(self, lib, path):
        self.lib = lib
        self.ptr = Ptr()
        status = lib.hasu_open(os.fsencode(path), c.byref(self.ptr), None)
        if status:
            raise RuntimeError("open", path, status)

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.lib.hasu_close(self.ptr)

    def __call__(self, op, **request):
        data = json.dumps(request, ensure_ascii=False).encode()
        response = Ptr()
        status = self.lib.hasu_call(self.ptr, op.encode(), data, None, None, c.byref(response), None)
        if status:
            raise RuntimeError(op, status)
        try:
            return json.loads(c.string_at(response))
        finally:
            self.lib.hasu_free(response)


def schema(path):
    db = sqlite3.connect(path.as_uri() + "?mode=ro", uri=True)
    try:
        return db.execute("PRAGMA user_version").fetchone()[0]
    finally:
        db.close()


def verify_migration(path):
    db = sqlite3.connect(path.as_uri() + "?mode=ro", uri=True)
    try:
        assert db.execute("PRAGMA foreign_key_check").fetchall() == []
        assert db.execute("PRAGMA integrity_check").fetchall() == [("ok",)]
        indexes = {name for (name,) in db.execute("SELECT name FROM sqlite_schema WHERE type='index'")}
        assert {"session_completion_order", "session_chronology", "active_questions", "review_due",
                "question_prompt", "question_section", "question_topic", "question_exam", "question_type"} <= indexes
        for table in ("archive", "review", "concept"):
            refs = db.execute(f"PRAGMA foreign_key_list({table})").fetchall()
            assert len(refs) == (2 if table == "concept" else 1)
            assert all(row[2] == "question" and row[4] == "id" for row in refs)
    finally:
        db.close()


if not __debug__:
    raise RuntimeError("Run without Python optimization so assertions are active")
first, legacy, third, desktop, candidate = map(library, sys.argv[1:])
for version, previous in [(1, first), (3, third)]:
    with tempfile.TemporaryDirectory() as folder:
        source = Path(folder) / "fixture.sqlite"
        with Handle(previous, source) as call:
            call("question.import", questions=[
                dict(uid=42, prompt="Original", type="fill", answer="old", opaque=[1, 2]),
                dict(prompt="Second", type="essay"),
            ])
            call("exam.start", count=2)
            call("exam.start", count=2)
            call("exam.complete", session=1, responses=[{"selection": ["old"]}, {"selection": ["response"]}])
            history = call("attempt.history")
            if version == 3:
                call("question.revise", row=1, revision=1,
                     question=dict(uid=42, prompt="Updated", type="fill", answer="new", opaque=[1, 2]))
                revisions = call("question.revisions", row=1)
            bank = call("question.export")
        assert schema(source) == version
        with Handle(candidate, ":memory:") as utility:
            assert utility("workspace.inspect", path=str(source))["schema"] == version
        with Handle(candidate, source) as call:
            assert call("question.export") == bank
            assert call("attempt.history") == history
            if version == 3:
                assert call("question.revisions", row=1) == revisions
            assert call("exam.resume", session=2)["questions"][0]["prompt"] == "Original"
            assert call("exam.complete", session=2, responses=[{"selection": ["old"]}, {}])["correct"] == 1
        assert schema(source) == 4
        verify_migration(source)
        refused = Ptr()
        status = previous.hasu_open(os.fsencode(source), c.byref(refused), None)
        assert status == 6 and not refused.value and schema(source) == 4
        print(f"Schema {version} migration, snapshot preservation and downgrade rejection passed")

with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / "working.sqlite"
    directory = Path(folder) / "backup"
    with Handle(legacy, source) as call:
        call("question.import", exam="Legacy", questions=[
            dict(prompt="順序", uid="q", choices={"Z": "last", "A": "first"}, answer="Z", opaque=[3, None]),
            dict(prompt="Manual", type="essay", rubric="hidden"),
        ])
        call("profile.save", id="exam", count=2)
        exam = call("exam.start", profile="exam")
        call("exam.start", profile="exam")
        result = call("exam.complete", session=1, responses=[{"selection": [0]}, {"selection": ["draft"]}])
        assert result["states"] == ["correct", "pending"]
        history = call("attempt.history")
        bank = call("question.export")
        call("review.record", row=1, now=0, rating="Again")
        call("concept.link", first=1, second=2)
    assert schema(source) == 2
    with Handle(candidate, ":memory:") as utility:
        assert utility("workspace.inspect", path=str(source)) == {"schema": 2, "requiresMigration": True}
        utility("workspace.backup", path=str(source), directory=str(directory))
    assert schema(source) == 2
    with Handle(legacy, directory / "workspace.sqlite") as call:
        assert call("attempt.history") == history
        assert call("question.export") == bank
    with Handle(candidate, source) as call:
        assert call("attempt.history") == history
        assert call("exam.resume", session=2)["questions"] == exam["questions"]
        call("exam.checkpoint", session=2, position=1, elapsedMs=50, revision=0,
             responses=[{"selection": [0]}, {"skipped": True}])
        call("question.patch", row=1, revision=1, fields={"prompt": "Changed"})
        call("study.create", id="set", rows=[2, 1])
    assert schema(source) == 4
    verify_migration(source)
    refused = Ptr()
    status = legacy.hasu_open(os.fsencode(source), c.byref(refused), None)
    assert status == 6 and not refused.value and schema(source) == 4
    with Handle(desktop, source) as call:
        assert call("attempt.history") == history
        assert call("exam.review", session=1)["result"] == result
        assert call("exam.result", session=2)["completed"] is False
        assert call("study.get", id="set")["rows"] == [2, 1]
        assert call("review.due", now=600000)[0]["row"] == 1
        assert call("concept.list") == [[1, 2]]
        assert call("exam.start", profile="exam")["questions"][0]["choices"] == ["last", "first"]
        call("question.delete", row=1, revision=2)
    with Handle(candidate, source) as call:
        assert call("exam.resume", session=2)["draft"]["elapsedMs"] == 50
        assert call("exam.finish", session=2, revision=1)["states"] == ["correct", "blank"]
        assert call("question.page", deleted=True)["items"][0]["revision"] == 3
    print("Schema 2 backup, migration, older binary rejection and schema 4 interoperability passed")
