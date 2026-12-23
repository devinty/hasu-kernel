"""Linux mixed-bank benchmark. Run with a shared library path and a row count."""
import ctypes as c
import json
import os
from pathlib import Path
import statistics
import subprocess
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
result = {}


def timed(key, fn):
    start = perf_counter()
    status = fn()
    result[key] = round(1000 * (perf_counter() - start), 3)
    if status:
        raise RuntimeError(key, status)


def call(key, op, request):
    wire = request if isinstance(request, bytes) else json.dumps(request).encode()
    output = ptr()
    timed(key, lambda: lib.hasu_call(db, op.encode(), wire, None, None, c.byref(output), None))
    if key in ("compact", "full"):
        result[key + "Bytes"] = len(c.string_at(output))
    session = json.loads(c.string_at(output))["session"] if key == "practice" else None
    lib.hasu_free(output)
    return session


def record(i):
    variant = i % 7
    data = [
        dict(choices=["red", "blue", "green"], correct=1),
        dict(choices={"C": "three", "A": "one", "B": "two"}, correct=[0, 2]),
        dict(type="truefalse", answer=False),
        dict(type="fill", answer="Äpfel"),
        dict(type="numerical", answer=0, tolerance=0),
        dict(type="descriptive", rubric="review"),
        dict(choices=["unknown", "unresolved"]),
    ][variant]
    return dict(uid=i, prompt=f"Item {i:06} " + ("長" * 1500 if i % 100 == 0 else "study"),
                exam="Practice", section=str(i % 10), topic=str(i % 3),
                explanation="x" * 160, meta={"source": i % 13}, **data)


def peak():
    with open("/proc/self/status") as status:
        return next(int(line.split()[1]) for line in status if line.startswith("VmHWM:"))


def run(path):
    timed("open", lambda: lib.hasu_open(os.fsencode(path), c.byref(db), None))
    phase = sys.argv[3]
    if phase == "create" and size:
        data = b"[" + b",".join(json.dumps(record(i), ensure_ascii=False).encode() for i in range(size)) + b"]"
        call("import", "question.import", data)
        del data
    if phase == "query":
        cases = {"page": {"limit": 25, "after": size // 2},
                 "prefix": {"search": f"Item {max(0,size-1):06}"},
                 "substring": {"search": f"{max(0,size-1):06}", "contains": True},
                 "filter": {"section": "3", "topic": "1", "type": "fill", "limit": 25}}
        for key, request in cases.items():
            call(key, "question.page", request)
            samples = []
            for _ in range(5):
                call("warm", "question.page", request)
                samples.append(result.pop("warm"))
            result[key + "Warm"] = statistics.median(samples)
        if size:
            n = min(size, 30)
            for i in range(4):
                call("start" if i == 0 else "startWarm", "exam.start", {"count": n})
                call("submit", "exam.complete", {"session": i + 1, "responses": [{}] * n})
        call("analytics", "learning.analytics", {})
    if phase == "group" and size:
        groups = [{"section": "0"}] if size == 1 else [{"section": str(j)} for j in range(5)]
        call("group", "exam.start", {"count": min(30, size), "groups": groups})
    if phase == "candidate":
        call("full", "question.browse", {})
        call("compact", "question.summaries", {})
        call("evidence", "learning.hierarchy", {"now": 0})
        if size:
            call("detail", "question.detail", {"row": 1})
            settings = {"count": min(30, size), "groups": [{}, {"section": "0"}]}
            call("maximumPreview", "exam.maximumPreview", {"settings": settings})
            rows = [{"row": i + 1, "revision": 1} for i in range(min(1000, size))]
            call("bulk", "question.bulkApply", {"action": "patch", "fields": {"topic": "new"}, "rows": rows})
    if phase == "history" and size:
        # Four completed query sessions and one open grouped exam precede this phase.
        for i in range(int(os.environ["HASU_HISTORY"])):
            session = call("practice", "exam.practice", {"rows": [1]})
            call("grade", "exam.complete", {"session": session, "responses": [{"selection": [i % 2]}]})
        call("rowEvidence", "learning.evidence", {})
        call("hierarchy", "learning.hierarchy", {"now": 0})
    if phase == "export":
        call("export", "question.export", {})
        call("exportWarm", "question.export", {})
    lib.hasu_close(db)
    result[phase + "PeakKiB"] = peak()
    print(json.dumps(result))


if len(sys.argv) == 5:
    run(sys.argv[4])
else:
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "mixed.sqlite"
        metrics = {"rows": size}
        phases = ["create", "query", "group", "export"]
        if "HASU_HISTORY" in os.environ:
            metrics["extraSessions"] = int(os.environ["HASU_HISTORY"]) if size else 0
            phases.extend(["candidate", "history"])
        for phase in phases:
            args = [sys.executable, __file__, *sys.argv[1:3], phase, str(path)]
            trial = json.loads(subprocess.check_output(args))
            trial[phase + "Open"] = trial.pop("open")
            metrics.update(trial)
        metrics["dbBytes"] = path.stat().st_size
        print(json.dumps(metrics))
