"""Opt-in ABI contracts. Run with the shared library as the sole argument."""
from client import Handle, library
import sys
import unittest

lib = library(sys.argv.pop(1))


class Contract(unittest.TestCase):
    def setUp(self):
        self.call = self.enterContext(Handle(lib, ":memory:"))

    def fails(self, status, op, **request):
        with self.assertRaises(RuntimeError) as error:
            self.call(op, **request)
        self.assertEqual(error.exception.args, (op, status))

    def test_duplicate_keys_across_small_object_boundary(self):
        import ctypes
        fields = ','.join(f'"k{i}":{i}' for i in range(32))
        for index in (0, 15, 16, 31):
            for prefix, suffix in [('', ''), ('"metadata":{', '}')]:
                raw = '{"prompt":"Q",' + prefix + fields + f',"k{index}":0' + suffix + '}'
                output = ctypes.c_void_p()
                status = lib.hasu_call(self.call.ptr, b"question.import", raw.encode(),
                                       None, None, ctypes.byref(output), None)
                self.assertEqual(status, 1)
                self.assertIsNone(output.value)
        self.assertEqual(self.call("question.list"), [])

    def test_diagnostics(self):
        source = dict(section=[], questions=[dict(prompt="Q", type="fill", answer="X"),
                                             dict(options=["A"]), 1, dict(type="fill")])
        report = self.call("question.inspectImport", **source)
        self.assertEqual((report["total"], report["eligible"], report["errors"]), (4, 1, 3))
        self.assertEqual([(d["code"], d["path"]) for d in report["diagnostics"][:4]],
                         [("invalidContext", []), ("missingPrompt", [1, 1]),
                          ("invalidRecord", [1, 2]), ("missingPrompt", [1, 3])])
        self.fails(1, "question.import", **source)
        self.assertEqual(self.call("question.list"), [])

    def test_alias_noop(self):
        self.call("question.import", prompt="Q", domain="D", topic="T")
        rows = [dict(row=1, revision=1)]
        self.fails(6, "question.bulkApply", action="patch", rows=rows, fields=dict(section="S"))
        self.assertEqual(self.call("question.bulkApply", action="patch", rows=rows,
                                   fields=dict(topic="T"))["affected"], 0)
        self.assertEqual(self.call("question.detail", row=1)["revision"], 1)

    def test_bounds(self):
        self.fails(1, "exam.maximumPreview", settings=dict(count=129, groups=[{}]*129))
        self.call("question.import", questions=[dict(prompt=str(i), type="fill", answer="x") for i in range(2)])
        page = self.call("question.summaries", limit=1)
        with Handle(lib, ":memory:") as other:
            with self.assertRaises(RuntimeError) as e:
                other("question.summaries", after=1, token=page["token"])
            self.assertEqual(e.exception.args[1], 6)

    def test_empty_denominators(self):
        self.call("question.import", questions=[dict(prompt="Q", type="descriptive"),
                                                dict(prompt="R", type="fill", answer="v")])
        self.call("exam.practice", rows=[1, 2])
        result = self.call("exam.complete", session=1, responses=[dict(selection=["essay"]), {}])
        self.call("review.record", row=2, now=0, rating="Good")
        data = self.call("learning.hierarchy", now=86400000, **{"from":result["completedAt"]})["total"]
        self.assertEqual((data["pending"], data["blank"], data["current"]["due"]), (1, 1, 1))
        self.assertIsNone(data["latestAccuracy"])
        self.assertEqual(self.call("learning.hierarchy", now=0, until=result["completedAt"])["total"]["sessions"], 0)


    def test_equivalence(self):
        a = dict(id=7, prompt="P", choices=["A","B"], correct=0)
        b = dict(a, id="7", choices=["B","A"], correct=1)
        c = dict(a, correct=1)
        self.call("question.import", questions=[a,b,c,a,dict(a,scenario="S"),dict(a,maxMarks=3),
                                                dict(a,choices=["A","A"]),dict(a,choices=["A","A"])])
        def rows(category):
            return [g["rows"] for g in self.call("question.duplicates", category=category)["groups"]]
        self.assertEqual(rows("externalId"), [[1,3,4,5,6,7,8]])
        self.assertEqual(rows("source"), [[1,4],[7,8]])
        self.assertEqual(rows("delivered"), [[1,2,4]])
        self.assertEqual(rows("conflict"), [[1,2,3,4,6]])
        self.call("question.delete", row=1,revision=1)
        self.assertEqual(rows("delivered"), [[2,4]])


    def test_group_evidence(self):
        a = dict(prompt="P", choices=["A","B"], correct=0)
        self.call("question.import", questions=[a,a,dict(a,correct=1)])
        self.call("exam.practice",rows=[1,2,3])
        self.call("exam.complete", session=1, responses=[dict(selection=[i]) for i in (1,0,1)])
        data = self.call("learning.equivalence", now=0)["total"]
        self.assertEqual((data["firstCorrect"],data["latestCorrect"],data["repeatGrades"]), (1,2,1))
        self.assertEqual(data["current"]["active"],2)
        self.assertEqual(self.call("learning.hierarchy",now=0)["total"]["uniqueGraded"],3)
        self.call("question.delete",row=1,revision=1)
        self.assertEqual(self.call("learning.equivalence",now=0)["total"]["current"]["graded"],2)


    def test_query(self):
        a = dict(id=7, prompt="Z", choices=["Straße%_","B"], correct=0,
                 exam="E", section="A",topic="shared",explanation="X::1")
        self.call("question.import",questions=[a,dict(a,prompt="A",section="B",id="7"),a,dict(prompt="D")])
        self.call("study.create",id="s",rows=[1,2,4])
        self.call("review.record",row=2,rating="Again",now=0)
        self.call("exam.practice",rows=[1,2])
        self.call("exam.complete",session=1,responses=[dict(selection=[1],confidence="Certain"),{}])
        self.call("exam.practice",rows=[3])
        self.call("exam.complete",session=2,responses=[dict(selection=[0])])
        def ids(**q):
            result=[]
            while True:
                page=self.call("question.query",limit=1,**q)
                result.extend(x["row"] for x in page["items"])
                if page["next"] is None:
                    return result
                q.update(after=page["next"],token=page["token"])
        for sort,order in dict(row=[1,2,3,4],reverse=[4,3,2,1],prompt=[2,4,1,3],
                               classification=[4,1,3,2],due=[2,1,3,4],recent=[3,1,2,4]).items():
            self.assertEqual(ids(sort=sort),order)
        self.assertEqual(ids(study="s",first="wrong",latest="wrong",confidentWrong=True),[1])
        self.assertEqual(ids(section=["A","C"],topic="shared",duplicate=True),[1,3])
        self.assertEqual(ids(attempted=True,graded=False,due=True,now=600000,id="7"),[2])
        self.assertEqual(ids(eligible=False,missing=True,unresolved=True),[4])
        self.assertEqual(ids(section=[]),[])
        self.assertEqual(ids(search="STRASSE%_",scope="choices"),[1,2,3])
        self.assertEqual(ids(search="::",scope="explanation",contains=True),[1,2,3])
        page=self.call("question.query",limit=1)
        self.fails(6,"question.query",sort="prompt",after=1,token=page["token"])
        self.fails(1,"question.query",sort="id; DROP TABLE question")


    def test_review(self):
        from tempfile import TemporaryDirectory
        with TemporaryDirectory() as tmp:
            path=tmp+"/reviews"
            with Handle(lib,path) as a, Handle(lib,path) as b:
                a("question.import",prompt="Q")
                first=a("review.read",row=1)
                other=b("review.read",row=1)
                self.assertIsNone(first["schedule"])
                a.cancel("review.rate",dict(row=1,token=first["token"],now=100,rating="Easy"))
                first=a("review.read",row=1)
                self.assertIsNone(first["schedule"])
                rated=a("review.rate",row=1,token=first["token"],now=100,rating="Good")
                self.assertEqual(rated["schedule"]["due"],86400100)
                with self.assertRaises(RuntimeError) as error:
                    b("review.rate",row=1,token=other["token"],now=200,rating="Again")
                self.assertEqual(error.exception.args[1],6)
            with Handle(lib,path) as reopened:
                with self.assertRaises(RuntimeError):
                    reopened("review.rate",row=1,token=rated["token"],now=0,rating="Hard")
                self.assertEqual(reopened("review.read",row=1)["schedule"],rated["schedule"])
                reopened("question.delete",row=1,revision=1)
                with self.assertRaises(RuntimeError):
                    reopened("review.read",row=1)
        self.fails(4,"review.read",row=9)

    def test_set_edit(self):
        self.call("question.import",questions=[dict(prompt="P",type="fill",answer="x"),dict(prompt="Q"),dict(prompt="R")])
        self.call("study.create",id="set",rows=[1,2])
        self.call("study.create",id="other",rows=[2,3])
        self.call("question.delete",row=2,revision=1)
        token=self.call("study.read",id="set")["token"]
        union=self.call("study.edit",id="set",action="union",other="other",token=token)
        self.assertEqual(union["rows"],[1,2,3])
        self.fails(6,"study.edit",id="set",action="remove",rows=[2],token=token)
        info=self.call("study.summary",id="set",now=0)
        self.assertEqual((info["available"],info["hidden"],info["unresolved"]),(1,[2],[3]))
        ordered=self.call("study.edit",id="set",action="reorder",rows=[3,1,2],token=union["token"])
        smaller=self.call("study.edit",id="set",action="remove",rows=[1],token=ordered["token"])
        final=self.call("study.edit",id="set",action="insert",rows=[1],position=2,token=smaller["token"])
        self.assertEqual(final["rows"],[3,2,1])


    def test_planning(self):
        bank = [dict(prompt=str(i),type="fill",answer="x",section=str(i%2)) for i in range(6)]
        self.call("question.import",questions=bank+[bank[-1],dict(prompt="missing")])
        self.call("exam.practice",rows=[1,2,3])
        self.call("exam.complete",session=1,responses=[dict(selection=["y"],confidence="Certain"),{},dict(selection=["x"])])
        self.call("review.record",row=2,now=0,rating="Again")
        def plan(**kw):
            return self.call("learning.plan",now=600000,**kw)
        for policy,ids in dict(unseen=[4,5,6,7],ungraded=[2,4,5,6,7],incorrect=[1],
                               blank=[2],due=[2],confidentWrong=[1],firstWrong=[1],latestWrong=[1]).items():
            self.assertEqual(sorted(plan(policy=policy)["rows"]),ids)
        self.assertEqual(len(plan(policy="balanced",identity="delivered")["rows"]),6)
        daily=plan(limit=5,maxNew=1,dueBudget=1,weakBudget=1)
        self.assertEqual(daily["rows"][:2],[2,1])
        self.assertEqual(daily["shortfall"],2)
        self.assertEqual(sum(daily["counts"].values()),3)
        self.assertEqual(plan(maxNew=0,dueBudget=0,weakBudget=0)["rows"],[])
        suggestions=self.call("learning.recommend",now=600000,limit=2)
        first=suggestions["suggestions"][0]
        self.assertIn("insufficientEvidence",first["reasons"])
        self.assertIn("confidentWrong",first["reasons"])
        self.assertNotIn("lowFirst",first["reasons"])
        self.assertEqual(self.call("exam.open")["sessions"],[])
        self.assertEqual(self.call("review.read",row=2)["schedule"]["due"],600000)
        chosen=self.call("learning.plan",**first["plan"])
        opened=self.call("exam.startPlan",**chosen)
        self.assertEqual([q["prompt"] for q in opened["questions"]],[str(i-1) for i in chosen["rows"]])
        self.fails(6,"exam.startPlan",**chosen)


    def test_scoring(self):
        bank=[dict(prompt="P",choices=["A","B","C"],correct=[0,2],maxMarks=4,explanation="private"),
              dict(prompt="N",type="numerical",answer=0,tolerance=0,negativeMark=1),
              dict(prompt="D",type="descriptive")]
        self.call("question.import",questions=bank)
        marking=dict(profileScoring=True,partial=True,selectionPenalty=0.5)
        opened=self.call("exam.practice",rows=[1,2,3],marking=marking)
        self.assertNotIn("private",str(opened))
        self.fails(6,"exam.scoring",session=1)
        self.call("question.patch",row=1,revision=1,fields=dict(explanation="changed",correct=2))
        self.call("question.delete",row=1,revision=2)
        self.assertNotIn("private",str(self.call("exam.resume",session=1)))
        result=self.call("exam.complete",session=1,responses=[dict(selection=x) for x in ([0,1],["1"],["essay"])])
        explanation=self.call("exam.scoring",session=1)
        self.assertEqual(explanation["result"],result)
        self.assertEqual([i["earned"] for i in explanation["items"]],[1.5,-1,0])
        self.assertEqual(explanation["items"][0]["explanation"],"private")
        self.assertEqual(explanation["items"][0]["deduction"],0.5)
        self.assertEqual(explanation["scorePercent"],10)
        self.assertEqual(sum(i["earned"] for i in explanation["items"]),result["points"])
        self.call("exam.practice",rows=[3])
        self.call("exam.complete",session=2,responses=[{}])
        self.assertIsNone(self.call("exam.scoring",session=2)["scorePercent"])


    def test_health(self):
        import sqlite3
        from tempfile import TemporaryDirectory
        from pathlib import Path
        with TemporaryDirectory() as tmp:
            path=Path(tmp)/"健康.sqlite"
            with Handle(lib,path) as h:
                h("question.import",questions=[dict(prompt="X",type="fill",answer="x") for _ in range(2)])
                h("exam.practice",rows=[1])
                h("exam.complete",session=1,responses=[{}])
                h("study.create",id="set",rows=[1,2])
                h("question.delete",row=2,revision=1)
                h("review.record",row=1,rating="Easy",now=0)
                data=h("workspace.health")
                self.assertTrue(data["healthy"],data)
                self.assertEqual(data["counts"]["completed"],1)
                h.cancel("workspace.health",{},False)
            db=sqlite3.connect(path)
            db.executescript("""
              UPDATE question SET revision=8, payload='{}' WHERE id=2;
              UPDATE session SET responses='[]';
              UPDATE study_set SET rows='[1,1,500]';
              UPDATE review SET payload='{"ease":-1}';
            """)
            db.close()
            before=path.read_bytes()
            with Handle(lib,path) as h:
                data=h("workspace.health",limit=2)
                self.assertTrue(data["truncated"])
                self.assertEqual(len(data["findings"]),2)
                self.assertEqual(data["total"],5)
                self.assertFalse(data["healthy"])
            self.assertEqual(before,path.read_bytes())


    def test_windows(self):
        from tempfile import TemporaryDirectory
        import sqlite3
        with TemporaryDirectory() as tmp:
            path=tmp+"/evidence"
            with Handle(lib,path) as h:
                h("question.import",prompt="P",type="fill",answer="yes")
                h("study.create",id="s",rows=[1])
                for i,answer in enumerate(["no","yes","no","yes"]):
                    h("exam.practice",rows=[1])
                    response=dict(selection=[answer])
                    if i!=3:
                        response["confidence"]="Certain" if i!=1 else "Unsure"
                    h("exam.complete",session=i+1,responses=[response])
            db=sqlite3.connect(path)
            with db:
                for i,ts in enumerate([10,10,25,20]):
                    db.execute("UPDATE session SET result=json_set(result,'$.completedAt',?) WHERE id=?",(ts,i+1))
            db.close()
            with Handle(lib,path) as h:
                report=h("learning.compare",before={"from":10,"until":20},after={"from":20,"until":26},study="s")
                for side in ["before","after"]:
                    w=report[side]
                    self.assertEqual((w["graded"],w["firstCorrect"],w["latestCorrect"]),(2,0,1))
                    self.assertEqual(w["confidence"]["Certain"]["wrong"],1)
                    self.assertIsNone(w["confidence"]["Guessing"]["accuracy"])
                self.assertEqual(report["change"]["accuracy"],0)
                self.assertEqual(report["after"]["confidence"]["Unsure"]["graded"],0)


    def test_bounded(self):
        import random
        rng=random.Random(704)
        for trial in range(300):
            n=rng.randrange(1,10)
            total=rng.randrange(0,1000)
            groups=[dict(weight=rng.randrange(1,20),max=rng.randrange(0,total+1)) for _ in range(n)]
            if sum(g["max"] for g in groups)<total:
                self.fails(1,"blueprint.bounded",total=total,groups=groups)
                continue
            counts=self.call("blueprint.bounded",total=total,groups=groups)
            self.assertEqual(sum(counts),total)
            self.assertTrue(all(0<=x<=g["max"] for x,g in zip(counts,groups)))
        groups=[dict(exam="A",min=1,max=1),dict(exam="B",weight=2),dict(excluded=True)]
        self.assertEqual(self.call("blueprint.bounded",total=3,groups=groups),[1,2,0])
        self.call("question.import",questions=[dict(prompt=str(i),type="fill",answer="x",exam=name)
                                              for i,name in enumerate("BBA")])
        settings=dict(count=3,mode="bounded",groups=groups)
        preview=self.call("exam.maximumPreview",settings=settings,guarded=True)
        self.assertTrue(preview["available"])
        self.assertEqual(self.call("exam.maximum",settings=settings,token=preview["token"])["questions"][0]["exam"],"A")
        self.fails(6,"exam.maximum",settings=settings,token=preview["token"])


    def test_lexical(self):
        prompt="enable tcp port 443 on the local test interface"
        self.call("question.import",questions=[dict(prompt=p,type="fill",answer=str(i)) for i,p in enumerate(
            [prompt,"not "+prompt,prompt.replace("443","444"),"ignore"])])
        page=self.call("question.similar",row=1,limit=1)
        self.assertEqual(page["matches"][0]["score"],0.9)
        self.assertTrue(page["matches"][0]["requiresReview"])
        self.assertEqual(self.call("question.similar",row=1,after=page["next"])["matches"][0]["row"],3)
        self.assertEqual(self.call("question.duplicates")["groups"],[])


    def test_invalid_persistence(self):
        from tempfile import TemporaryDirectory
        import sqlite3
        with TemporaryDirectory() as tmp:
            path=tmp+"/invalid.sqlite"
            with Handle(lib,path) as h:
                h("question.import",prompt="essay",type="descriptive")
                h("exam.start")
                h("exam.checkpoint",session=1,revision=0,position=0,elapsedMs=1,responses=[dict(selection=["text"])])
                h("review.record",row=1,now=1,rating="Easy")
            db=sqlite3.connect(path)
            db.executescript("""
              UPDATE session SET snapshot=json_set(snapshot,'$.draft.responses[0].grade','correct');
              UPDATE review SET payload=json_set(payload,'$.due',-1);
            """)
            db.close()
            with Handle(lib,path) as h:
                for op,args in [("review.read",dict(row=1)),("review.record",dict(row=1,now=2,rating="Good")),
                                ("exam.resume",dict(session=1)),("exam.finish",dict(session=1,revision=1))]:
                    with self.assertRaises(RuntimeError) as error:
                        h(op,**args)
                    self.assertEqual(error.exception.args[1],2)
                self.assertFalse(h("exam.result",session=1)["completed"])
                self.assertEqual(h("workspace.health")["total"],2)

    def test_selector_cancellation(self):
        self.call("question.import",questions=[dict(prompt=str(i),type="fill",answer="x") for i in range(256)])
        for op,request in [("question.query",dict(search="no match")),("learning.plan",dict(now=0)),
                           ("learning.compare",dict(before={"from":0,"until":1},after={"from":1,"until":2})),
                           ("question.duplicates",{}),("exam.maximum",dict(settings=dict(count=10)))]:
            self.call.cancel(op,request,False)
        self.assertEqual(self.call("exam.open")["sessions"],[])


    def test_invalid_completion_order(self):
        from tempfile import TemporaryDirectory
        import sqlite3
        with TemporaryDirectory() as tmp:
            path=tmp+"/history.sqlite"
            with Handle(lib,path) as h:
                h("question.import",prompt="Q",type="fill",answer="x")
                h("exam.start")
                h("exam.complete",session=1,responses=[{}])
            db=sqlite3.connect(path)
            db.execute("UPDATE session SET completion_order=NULL")
            db.commit()
            db.close()
            with Handle(lib,path) as h:
                for op in ("learning.evidence","learning.hierarchy","learning.plan"):
                    with self.assertRaises(RuntimeError) as e:
                        h(op,now=0)
                    self.assertEqual(e.exception.args[1],2)


if __name__ == "__main__":
    unittest.main()
