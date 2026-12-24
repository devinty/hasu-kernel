"""Replay the published wire examples, checking every advertised contract."""
from client import Handle, library
from pathlib import Path
import tempfile
import json
import sys
import os

if not __debug__:
    raise RuntimeError("Assertions are required")
lib = library(str(Path(sys.argv[1]).resolve()))
output = Path(__file__).resolve().parents[1] / "examples.jsonl"
records = []


def exercise(h):
    def send(name, **args):
        reply = h(name, **args)
        records.append(dict(operation=name, request=args, response=reply))
        return reply

    caps = send("kernel.capabilities")
    send("workspace.summary")
    source = dict(prompt="One", type="fill", answer="1", explanation="Count one.")
    bank = dict(section="S", questions=[source, dict(source,prompt="One more"),source])
    for op in ("question.inspectImport", "question.preview", "question.import"):
        send(op, **bank)
    for op in ("question.list","question.page","question.browse","question.summaries","question.export"):
        send(op)
    send("question.query",sort="prompt",section=["S"])
    send("question.facets",by="section")
    send("question.detail",row=1)
    send("question.duplicates")
    send("question.similar",row=1,percent=50)
    send("question.patch",row=1,revision=1,fields=dict(topic="T"))
    send("question.revise",row=1,revision=2,question=source)
    send("question.delete",row=1,revision=3)
    send("question.restore",row=1,revision=4)
    send("question.revisions",row=1)
    edit = dict(action="patch",fields=dict(topic="T"),rows=[dict(row=2,revision=1)])
    send("question.bulkPreview",**edit)
    send("question.bulkUndo",**send("question.bulkApply",**edit)["undo"])
    send("concept.exact")
    send("concept.link",first=1,second=2)
    send("concept.list")
    send("profile.save",id="p",count=1)
    send("profile.list")
    send("study.save",id="old",rows=[2])
    send("study.get",id="old")
    send("study.delete",id="old")
    send("study.create",id="set",rows=[1,2])
    send("study.list")
    send("study.summary",id="set",now=0)
    token=send("study.read",id="set")["token"]
    token=send("study.edit",id="set",token=token,action="reorder",rows=[2,1])["token"]
    send("study.replace",id="set",token=token,rows=[1])
    send("study.remove",id="set",token=h("study.read",id="set")["token"])
    send("blueprint.allocate",total=3,weights=[1,2])
    send("blueprint.bounded",total=3,groups=[dict(max=1),{}])
    send("exam.preview",profile="p")
    send("exam.start",profile="p")
    send("exam.open")
    send("exam.checkpoint",session=1,revision=0,position=0,elapsedMs=100,
         responses=[dict(selection=["1"],confidence="Certain")])
    send("exam.resume",session=1)
    send("exam.finish",session=1,revision=1)
    for op in ("exam.result","exam.review","exam.scoring"):
        send(op,session=1)
    send("exam.practice",rows=[2])
    send("exam.complete",session=2,responses=[dict(selection=["0"])])
    for op in ("exam.drawPreview","exam.draw"):
        send(op,seed=42,settings=dict(count=1))
    settings=dict(count=2,groups=[{},dict(section="S")])
    token=send("exam.maximumPreview",settings=settings,guarded=True)["token"]
    send("exam.maximum",settings=settings,token=token)
    for op in ("attempt.page","attempt.history","learning.analytics","learning.evidence"):
        send(op)
    send("learning.breakdown",by="section")
    send("learning.hierarchy",now=0)
    send("learning.equivalence",now=0)
    send("learning.compare",before={"from":0,"until":1},after={"from":1,"until":253402300799999})
    send("learning.recommend",now=0)
    plan=send("learning.plan",now=0,limit=2)
    send("exam.startPlan",rows=plan["rows"],token=plan["token"])
    send("review.schedule",rating="Good",now=0)
    send("review.record",row=2,rating="Again",now=0)
    send("review.due",now=600000)
    send("review.workload",now=600000)
    token=send("review.read",row=2)["token"]
    send("review.rate",row=2,rating="Good",now=600000,token=token)
    send("workspace.health")
    send("workspace.inspect",path="bank.sqlite")
    send("workspace.backup",path="bank.sqlite",directory="backup")
    send("workspace.preflight",path="bank.sqlite")
    send("workspace.verifyBackup",path="backup/workspace.sqlite")
    send("workspace.restore",path="backup/workspace.sqlite",directory="restored")
    send("workspace.migrate",path="restored/workspace.sqlite")
    assert set(caps["features"]) == {x["operation"] for x in records}
    assert all(v == 1 for v in caps["features"].values())


def normalized(value):
    if isinstance(value,list):
        return list(map(normalized,value))
    if isinstance(value,dict):
        return {k:("*" if k in ("token","completedAt","createdMs","bytes") else normalized(v)) for k,v in value.items()}
    return value


cwd=Path.cwd()
with tempfile.TemporaryDirectory() as directory:
    try:
        os.chdir(directory)
        with Handle(lib,"bank.sqlite") as handle:
            exercise(handle)
    finally:
        os.chdir(cwd)
if sys.argv[2:]==["--record"]:
    output.write_text("".join(json.dumps(x,separators=(",",":"))+"\n" for x in records))
else:
    expected=[json.loads(line) for line in output.read_text().splitlines()]
    for actual,saved in zip(records,expected,strict=True):
        assert normalized(actual)==normalized(saved),actual["operation"]
print(len(records),"operation examples checked")
