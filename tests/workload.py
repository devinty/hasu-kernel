"""Linux ABI workload. Run each size in a fresh process with a shared Release build."""
import ctypes as c
import json
import os
import sqlite3
import sys
import tempfile
from time import perf_counter

lib = c.CDLL(sys.argv[1])
size = int(sys.argv[2])
ptr = c.c_void_p
lib.hasu_open.argtypes = [c.c_char_p, c.POINTER(ptr), ptr]
lib.hasu_call.argtypes = [ptr, c.c_char_p, c.c_char_p, ptr, ptr, c.POINTER(ptr), ptr]
lib.hasu_free.argtypes = lib.hasu_close.argtypes = [ptr]
lib.hasu_free.restype = lib.hasu_close.restype = None
db = ptr()
metrics = {"rows": size}


def memory(key):
    with open("/proc/self/status") as status:
        return next(int(line.split()[1]) for line in status if line.startswith(key + ":"))


def measure(label, fn):
    start = perf_counter()
    status = fn()
    metrics[label] = round((perf_counter() - start) * 1000, 3)
    if status != (3 if label == "cancel" else 0):
        raise RuntimeError(label, status)


def call(label, op, data, callback=None):
    wire = data if isinstance(data, bytes) else json.dumps(data).encode()
    operation = op.encode()
    result = ptr()
    measure(label, lambda: lib.hasu_call(db, operation, wire, callback, None, c.byref(result), None))
    lib.hasu_free(result)


@c.CFUNCTYPE(c.c_int32, ptr, c.c_uint64, c.c_uint64)
def stop(context, done, total):
    return int(done >= 1)


def record(i):
    return dict(uid=i, prompt=f"Record {i:05}", choices=["A", "B", "C", "D"],
                correct=[i % 4], section=str(i % 10), topic="Topic", explanation="x" * 200)


with tempfile.TemporaryDirectory() as directory:
    path = os.path.join(directory, "test.db")
    name = os.fsencode(path)
    measure("create", lambda: lib.hasu_open(name, c.byref(db), None))
    metrics["idleKiB"] = memory("VmRSS")
    bank = b"[" + b",".join(json.dumps(record(i)).encode() for i in range(size)) + b"]"
    call("import", "question.import", bank)
    del bank
    lib.hasu_close(db)
    # Only transform the disposable fixture. Reproduce the schema 2 question layout.
    conn = sqlite3.connect(path)
    conn.executescript("""
      DROP TABLE archive; DROP TABLE study_set; DROP INDEX review_due;
      CREATE TABLE legacy(id INTEGER PRIMARY KEY,payload TEXT NOT NULL,projection TEXT NOT NULL,context TEXT NOT NULL);
      INSERT INTO legacy SELECT id,payload,projection,context FROM question;
      DROP TABLE question; ALTER TABLE legacy RENAME TO question; PRAGMA user_version=2; VACUUM;
    """)
    conn.close()
    measure("migrate", lambda: lib.hasu_open(name, c.byref(db), None))
    lib.hasu_close(db)
    measure("open", lambda: lib.hasu_open(name, c.byref(db), None))
    call("page", "question.page", {"section": "7", "limit": 25})
    call("prefix", "question.page", {"search": f"Record {size-1:05}"})
    call("substring", "question.page", {"search": f"{size-1:05}", "contains": True})
    call("cancel", "question.page", {}, stop)
    call("revise", "question.revise", {"row": 1, "revision": 1, "question": dict(record(0), prompt="Edited")})
    call("delete", "question.delete", {"row": 1, "revision": 2})
    call("restore", "question.restore", {"row": 1, "revision": 3})
    call("start", "exam.start", {"count": 30})
    call("complete", "exam.complete", {"session": 1, "responses": [{"selection": [0]}] * 30})
    call("review", "exam.review", {"session": 1})
    call("analytics", "learning.analytics", {})
    call("export", "question.export", {})
    lib.hasu_close(db)
    metrics.update(peakKiB=memory("VmHWM"), dbBytes=os.path.getsize(path))
    print(json.dumps(metrics))
