"""Seeded, independent arithmetic and enumeration checks against a shared build."""
from fractions import Fraction
from itertools import product
import math
import random
import sys
from client import Handle, library

if not __debug__:
    raise RuntimeError("Assertions are required")
lib=library(sys.argv[1])
rng=random.Random(830471)


def weighted(total, weights):
    exact=[Fraction(total*w,sum(weights)) for w in weights]
    floors=[int(value) for value in exact]
    rest=total-sum(floors)
    winners=sorted(range(len(weights)), key=lambda i: (floors[i]-exact[i],i))[:rest]
    return [v+(i in winners) for i,v in enumerate(floors)]


with Handle(lib,":memory:") as h:
    for weights in product(range(4),repeat=3):
        if not sum(weights):
            continue
        for n in range(10):
            assert h("blueprint.allocate",total=n,weights=weights)==weighted(n,weights)
    for i in range(500):
        weights=[rng.randrange(1,10001) for _ in range(rng.randrange(1,80))]
        total=rng.randrange(1000001)
        assert h("blueprint.allocate",total=total,weights=weights)==weighted(total,weights)
    print("1130 exact rational allocation checks")

with Handle(lib,":memory:") as h:
    bank=[dict(prompt=str(i),type="fill",answer="x",exam=str(i%2),section=str(i%3),topic=str(i%4)) for i in range(7)]
    h("question.import",questions=bank)
    for trial in range(125):
        groups=[]
        for _ in range(rng.randrange(1,5)):
            group=dict(quota=rng.randrange(1,4))
            for field in ("exam","section","topic"):
                if rng.randrange(2):
                    group[field]=str(rng.randrange(3))
            groups.append(group)
        # Exhaust all possible occupied row subsets independently of flow.
        possible={0}
        for group in groups:
            ids=[1<<i for i,q in enumerate(bank) if all(k=="quota" or q[k]==v for k,v in group.items())]
            for _ in range(group["quota"]):
                possible.update({used|bit for used in possible for bit in ids})
        expected=max(mask.bit_count() for mask in possible)
        total=sum(g["quota"] for g in groups)
        settings=dict(mode="manual",count=total,groups=groups)
        result=h("exam.maximumPreview",settings=settings,seed=trial)
        assert result["maximum"]==expected and result["available"]==(total==expected)
        if expected==total:
            rows=h("exam.maximum",settings=settings,seed=trial)["questions"]
            assert len(set(q["prompt"] for q in rows))==total
            pos=0
            for g in groups:
                for q in rows[pos:pos+g["quota"]]:
                    assert all(k=="quota" or q[k]==v for k,v in g.items())
                pos+=g["quota"]
    print("125 generated cross-classification allocation checks")

with Handle(lib,":memory:") as h:
    h("question.import",questions=[dict(prompt=str(i),type="fill",answer="x") for i in range(31)])
    seen={}
    states=[]
    for _ in range(100):
        rows=rng.sample(range(1,32),rng.randrange(1,15))
        session=h("exam.practice",rows=rows)["session"]
        answers=[]
        for row in rows:
            state=rng.choice(["correct","wrong","blank"])
            seen.setdefault(row,[])
            if state!="blank":
                seen[row].append(state)
            states.append(state)
            answers.append({} if state=="blank" else dict(selection=["x" if state=="correct" else "y"]))
        h("exam.complete",session=session,responses=answers)
    total=h("learning.hierarchy",now=0)["total"]
    graded=[g for g in seen.values() if g]
    assert total["presentations"]==len(states)
    assert total["uniqueGraded"]==len(graded)
    assert total["correct"]==states.count("correct") and total["wrong"]==states.count("wrong")
    assert total["repeatGrades"]==sum(len(g)-1 for g in graded)
    assert total["firstCorrect"]==sum(g[0]=="correct" for g in graded)
    assert total["latestCorrect"]==sum(g[-1]=="correct" for g in graded)
    assert total["improved"]==sum(g[0]=="wrong" and g[-1]=="correct" for g in graded)
    print("100-session evidence sequence checked")

with Handle(lib,":memory:") as h:
    h("question.import",prompt="N",type="numerical",answer=1,tolerance=0.25)
    for value in [math.nextafter(.75,0),.75,1,1.25,math.nextafter(1.25,2),1e300]:
        session=h("exam.start")["session"]
        result=h("exam.complete",session=session,responses=[dict(selection=[repr(value)])])
        assert result["correct"]==int(.75<=value<=1.25)
    for rating,quality in dict(Again=2,Hard=3,Good=4,Easy=5).items():
        for reps in (0,1,2,999999,1000000):
            previous=dict(interval=7,repetitions=reps,ease=2.5)
            now=253402300799999
            state=h("review.schedule",rating=rating,now=now,previous=previous)
            expected=0 if rating=="Again" else min(1000000,reps+1)
            interval=0 if not expected else 1 if expected==1 else 6 if expected==2 else 18
            assert state["interval"]==interval and state["repetitions"]==expected
            assert state["due"]==now+(interval*86400000 or 600000)
            assert math.isclose(state["ease"],{2:2.18,3:2.36,4:2.5,5:2.6}[quality])
    print("Numerical boundaries and 20 scheduling calculations checked")
