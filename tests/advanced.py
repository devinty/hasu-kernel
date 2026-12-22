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


if __name__ == "__main__":
    unittest.main()
