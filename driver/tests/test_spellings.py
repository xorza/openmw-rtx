import unittest

from driver.spellings import narrowed, refused


class NarrowedTest(unittest.TestCase):
    def test_a_path_narrowed_in_code_is_named_and_one_in_a_comment_or_spelled_whole_is_not(self):
        text = (
            "const std::string a = path.string();\n"
            "// path.string() says what the old spelling did\n"
            "const std::string b = Files::pathToUnicodeString(path);\n"
            "const std::u8string c = path.u8string();\n"
            "const std::string d = path.generic_string(); // narrowed\n"
        )
        self.assertEqual([line.split(":")[1] for line in narrowed("a.cpp", text)], ["1", "5"])


class MemberLambdaTest(unittest.TestCase):
    TEXT = (
        "        std::string mTitle = [] {\n"
        "        osg::ref_ptr<osg::Group> mTree = [this] {\n"
        "        std::map<int, int> mRows{ [](int a) { return a; }(1) };\n"
        "        std::string mNamed = makeTitle();\n"
        "        const auto title = [&] {\n"
        "        int mCell = sCells[0];\n"
        "        [[nodiscard]] bool mIsHeld = false;\n"
    )

    def test_a_member_a_header_makes_by_a_lambda_is_named_and_a_named_function_or_a_local_is_not(self):
        self.assertEqual([line.split(":")[1] for line in refused("a.hpp", self.TEXT)], ["1", "2", "3"])

    def test_a_source_has_one_numbering_and_may(self):
        self.assertEqual(refused("a.cpp", self.TEXT), [])


if __name__ == "__main__":
    unittest.main()
