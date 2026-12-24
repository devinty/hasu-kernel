"""Linux. Pass Release candidate and schema 3 shared library paths."""
import ctypes as c
import json
import resource
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path
from client import Handle, Ptr, library

if len(sys.argv) == 3:
    for n in (100, 1000, 10000, 50000, 100000):
        subprocess.run([sys.executable, "-B", __file__, *sys.argv[1:], str(n)], check=True)
    sys.exit()

lib, old = map(library, sys.argv[1:3])
n = int(sys.argv[3])
metrics = {"rows": n}
clock = time.perf_counter_ns


def timed(name, call, repeats=1):
    start = clock()
    for _ in range(repeats):
        call()
    metrics[name] = round((clock() - start) / repeats / 1e6, 3)


with tempfile.TemporaryDirectory() as folder, Handle(lib, ":memory:") as utility:
    root = Path(folder)
    path = root / "study.sqlite"
    backup = root / "snapshot" / "workspace.sqlite"
    timed("capabilities", lambda: utility("kernel.capabilities"), 100)
    timed("initialize", lambda: Handle(lib, root / "empty").__exit__())
    with Handle(old, path) as h:
        for start in range(0, n, 1000):
            h("question.import", questions=[dict(prompt=f"学習 {i}", id=2**54+i,
                                                  type="fill", answer="x", extra=[i])
                                             for i in range(start, min(n, start+1000))])
        for i in range(1, n//100+1):
            h("question.revise", row=i, revision=1, question=dict(id=2**54+i-1, prompt=f"改 {i}", type="fill", answer="x"))
            h("review.record", row=i, rating="Good", now=i)
        for _ in range(max(1, n//10000)):
            session = h("exam.start", count=10)["session"]
            h("exam.complete", session=session, responses=[dict(selection=["x"], confidence="Certain")]*10)
    before = path.stat().st_size
    timed("preflight", lambda: utility("workspace.preflight", path=str(path)), 100)
    stop = threading.Event()
    peak = [0]

    def sample():
        while not stop.wait(.005):
            peak[0] = max(peak[0], temporary_bytes())

    def temporary_bytes():
        total = 0
        for f in root.rglob("*"):
            if f.name.endswith(("-journal","-wal","-shm")) or f.name == "incomplete.sqlite":
                try:
                    total += f.stat().st_size
                except FileNotFoundError:
                    pass
        return total

    sampler = threading.Thread(target=sample)
    sampler.start()
    try:
        timed("migration", lambda: utility("workspace.migrate", path=str(path)))
        metrics["growth"] = path.stat().st_size - before
        with Handle(lib, path) as h:
            for start in range(0, n, 1000):
                h("study.create", id=str(start), rows=list(range(min(start+100,n), start, -1)))
        timed("reopen", lambda: Handle(lib, path).__exit__(), 10)
        timed("history", lambda: utility("workspace.migrate", path=str(path)))
        timed("backup", lambda: utility("workspace.backup", path=str(path), directory=str(backup.parent)))
        metrics["bytes"] = backup.stat().st_size
        timed("verify", lambda: utility("workspace.verifyBackup", path=str(backup)))
        timed("restore", lambda: utility("workspace.restore", path=str(backup), directory=str(root/"restore")))

        @c.CFUNCTYPE(c.c_int32, Ptr, c.c_uint64, c.c_uint64)
        def cancel(_, done, total):
            if done:
                stamp.append(clock())
                return 1
            return 0

        stamp = []
        request = json.dumps(dict(path=str(path), directory=str(root/"cancel"))).encode()
        rc = lib.hasu_call(utility.ptr, b"workspace.backup", request, cancel, None, c.byref(Ptr()), None)
        elapsed = clock() - stamp[0]
        assert rc == 3
        metrics["cancel"] = round(elapsed / 1e6, 3)
    finally:
        stop.set()
        sampler.join()
    metrics.update(temp=peak[0], rssKiB=resource.getrusage(resource.RUSAGE_SELF).ru_maxrss)
    print(json.dumps(metrics), flush=True)
