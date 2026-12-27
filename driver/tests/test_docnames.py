import unittest

from driver.docnames import misnamed_members

SOURCES = {
    "a.hpp": "namespace Rtx\n{\n    class Base { void inherited(); };\n"
             "    class Queue final : public Base\n    {\n        ~Queue();\n        void take(int count);\n"
             "        // void renamed();\n    };\n    using Line = Queue;\n    void loose();\n}\n",
    "b.cpp": "void Rtx::Queue::definedHere() {}\n",
    "c.hpp": "enum class Kind\n{\n    Open,\n};\ntemplate <class T>\nstruct Pool<T*>\n{\n    T* mHeld;\n};\n",
    "d.hpp": "namespace osg\n{\n    class Node;\n}\nstruct Node\n{\n    int mMine;\n};\n",
}


class DocNamesTest(unittest.TestCase):
    def test_a_comments_member_is_one_its_type_has(self):
        """Each comment, and whether it is refused."""
        cases = [
            ("`Queue::take` is the type's own", False),
            ("`Rtx::Queue::take(count)` is spelled whole, and as a call", False),
            ("`Queue::~Queue` is its destructor", False),
            ("`Queue::inherited` is its base's", False),
            ("`Line::take` is what the alias names", False),
            ("`Queue::definedHere` is defined of it elsewhere", False),
            ("`Kind::Open` is an enumerator", False),
            ("`Pool::mHeld` is a specialization's", False),
            ("`Rtx::loose` is a namespace's", False),
            ("`Queue::renamed` stands in a comment alone", True),
            ("`Queue::mHeld` is another type's", True),
            ("`Rtx::Queue::gone` is nobody's", True),
            ("`Rtx::gone` is no name of the namespace", True),
            ("`Kind::Shut` is no enumerator", True),
            ("`Absent::take` is of a type the tree does not declare", False),
            ("`osg::Node::getName` is a library's, though the tree has a Node", False),
            ("`Node::getName` is the tree's Node", True),
            ("Queue::gone with no backticks is prose", False),
        ]
        for comment, refused in cases:
            with self.subTest(comment):
                sources = {**SOURCES, "held.cpp": f"int held = 0; // {comment}\n"}
                self.assertEqual(len(misnamed_members(sources, ["held.cpp"])), int(refused))

    def test_a_finding_names_its_file_line_and_name_and_a_file_not_held_is_not_read(self):
        sources = {**SOURCES, "held.cpp": "/// Fine.\n/// `Queue::gone` and `Kind::Shut`.\n",
                   "other.cpp": "// `Queue::gone`\n"}
        self.assertEqual(misnamed_members(sources, ["held.cpp"]), [
            "held.cpp:2: `Queue::gone` names no member of Queue",
            "held.cpp:2: `Kind::Shut` names no member of Kind",
        ])
        self.assertEqual(misnamed_members(sources, []), [])
