"""Executable design examples only. No Kernel bindings or database access."""
from dataclasses import dataclass
import math


@dataclass(frozen=True)
class Decision:
    session: int
    position: int
    revision: int
    previous: str
    grade: str
    feedback: str
    utc_ms: int


def append(submission, history, session, position, expected, grade, feedback, utc_ms):
    if session != submission["session"] or not 0 <= position < len(submission["items"]):
        raise ValueError("target")
    item = submission["items"][position]
    if item["type"] != "descriptive" or item["state"] != "pending":
        raise ValueError("not pending at submission")
    prior = [entry for entry in history if (entry.session, entry.position) == (session, position)]
    if expected != len(prior):
        raise ValueError("stale")
    if grade not in ("correct", "wrong", "pending") or not 0 <= utc_ms <= 253402300799999:
        raise ValueError("decision")
    if len(feedback.encode("utf-8")) > 4096:
        raise ValueError("feedback")
    previous = prior[-1].grade if prior else "pending"
    return history + (Decision(session, position, expected+1, previous, grade, feedback, utc_ms),)


def effective(submission, history):
    # Simple scoring example with frozen contributions for each manual outcome.
    states = [q["state"] for q in submission["items"]]
    for entry in history:
        if entry.session == submission["session"]:
            states[entry.position] = entry.grade
    parts = [q["contributions"][state] for q, state in zip(submission["items"], states)]
    points = math.fsum(p[0] for p in parts)
    maximum = math.fsum(p[1] for p in parts)
    return states, points, maximum


def timing(duration_ms, extension_ms, elapsed_ms):
    if min(duration_ms, extension_ms, elapsed_ms) < 0 or duration_ms+extension_ms > 2**63-1:
        raise ValueError("duration")
    remaining=duration_ms+extension_ms-elapsed_ms
    return max(0,remaining), remaining<=0


if __name__ == "__main__":
    submitted = dict(session=9, items=[
        dict(type="choice",state="correct",contributions=dict(correct=(1,1))),
        dict(type="descriptive",state="pending",contributions=dict(pending=(0,0),correct=(4,4),wrong=(-1,4)))])
    first=append(submitted,(),9,1,0,"correct","initial",100)
    revised=append(submitted,first,9,1,1,"wrong","correction",90)
    withdrawn=append(submitted,revised,9,1,2,"pending","withdrawn",90)
    assert effective(submitted,())==(["correct","pending"],1,1)
    assert effective(submitted,first)==(["correct","correct"],5,5)
    assert effective(submitted,revised)==(["correct","wrong"],0,5)
    assert effective(submitted,withdrawn)==effective(submitted,())
    assert revised[-1].previous=="correct" and revised[-1].revision==2
    for args in [(9,1,0,"wrong","",90),(9,0,0,"correct","",90),(10,1,0,"correct","",90),
                 (9,1,1,"invalid","",90),(9,1,1,"wrong","字"*1366,90),(9,1,1,"wrong","",-1)]:
        try:
            append(submitted,first,*args)
        except ValueError:
            continue
        raise AssertionError(args[:3])
    assert timing(60000,10000,69999)==(1,False)
    assert timing(60000,10000,70000)==(0,True)
    assert timing(60000,10000,80000)==(0,True)
    print("Decision and advisory timing model checks passed")
