import shutil
import tempfile
import unittest
from pathlib import Path, PurePosixPath

from driver.normalize import Exists, Unnormalizable, normalized, spans

# A source of the tree, so the rules reach it.
NAME = "apps/openmw/mwworld/thing.cpp"


def integers(text: str, name: str = NAME) -> str:
    return normalized(name, text, rules=["integers"])


class SpansTest(unittest.TestCase):
    def test_the_pieces_join_to_the_text_and_only_code_is_code(self):
        text = ('int a = 1\'000; // int b\nauto s = "int"; auto r = R"x(int "q")x"; /* int\nc */ char c = \'i\';\n'
                'auto w = u8"int"; auto l = L\'x\';\n')
        pieces = spans(text)
        self.assertEqual("".join(piece.text for piece in pieces), text)
        code = "".join(piece.text for piece in pieces if piece.code)
        self.assertEqual(code, "int a = 1'000; \nauto s = ; auto r = ;  char c = ;\nauto w = ; auto l = ;\n")


class GuardsTest(unittest.TestCase):
    HEADER = "apps/openmw/mwworld/thing.hpp"

    def guards(self, text: str, name: str = HEADER) -> str:
        return normalized(name, text, rules=["guards"])

    def test_a_guard_round_the_whole_header_becomes_pragma_once(self):
        body = "#include <vector>\n\n#if A\nint a;\n#else\nint b;\n#endif\n"
        wanted = f"#pragma once\n\n{body}"
        for before in (f"#ifndef THING_H\n#define THING_H\n\n{body}\n#endif\n",
                       # No blank line after it, a name in the comment that closes it, and no last newline.
                       f"#ifndef THING_H\n#define THING_H\n{body}#endif // THING_H",
                       f"# ifndef THING_H\n# define THING_H /* once */\n\n\n{body}\n\n#endif /* THING_H */\n"):
            with self.subTest(before=before):
                self.assertEqual(self.guards(before), wanted)
        self.assertEqual(self.guards(wanted), wanted)
        # A comment ahead of the guard stays ahead.
        self.assertEqual(self.guards("// Of #ifndef.\n#ifndef T\n#define T\nint a;\n#endif\n"),
                         "// Of #ifndef.\n#pragma once\n\nint a;\n")

    def test_what_is_no_guard_of_the_whole_header_stands(self):
        for text in ("#ifndef T\n#define T\nint a;\n#endif\nint b;\n",
                     "int b;\n#ifndef T\n#define T\nint a;\n#endif\n",
                     "#ifndef T\n#define T\nint a;\n#else\nint b;\n#endif\n",
                     "#ifndef T\n#define T\n#endif\n#ifndef U\n#define U\n#endif\n",
                     "#ifndef T\n#define U\nint a;\n#endif\n",
                     "#ifndef T\n#define T 1\nint a;\n#endif\n",
                     "#ifndef T\n#define T\nint a;\n#endif /* over\ntwo lines */\n",
                     "#ifdef T\n#define T\nint a;\n#endif\n",
                     "int a;\n"):
            with self.subTest(text=text):
                self.assertEqual(self.guards(text), text)
        guarded = "#ifndef T\n#define T\nint a;\n#endif\n"
        # A source has no guard, and a header GLSL reads keeps the one GLSL needs.
        for name in (NAME, "components/rtx/shaders/thing.h"):
            self.assertEqual(self.guards(guarded, name), guarded)

    def test_a_header_added_with_a_guard_takes_its_standard_header_after_the_pragma(self):
        self.assertEqual(normalized(self.HEADER, "#ifndef T\n#define T\n\nint a;\n#endif\n"),
                         "#pragma once\n\n#include <cstdint>\n\nstd::int32_t a;\n")


class IntegersTest(unittest.TestCase):
    def test_every_spelling_becomes_its_fixed_width_and_the_rest_stand(self):
        cases = [
            ("int a;", "std::int32_t a;"),
            ("signed a;", "std::int32_t a;"),
            ("signed int a;", "std::int32_t a;"),
            ("unsigned a;", "std::uint32_t a;"),
            ("unsigned int a;", "std::uint32_t a;"),
            ("short a;", "std::int16_t a;"),
            ("short int a;", "std::int16_t a;"),
            ("signed short a;", "std::int16_t a;"),
            ("unsigned short a;", "std::uint16_t a;"),
            ("unsigned short int a;", "std::uint16_t a;"),
            ("unsigned char a;", "std::uint8_t a;"),
            ("signed char a;", "std::int8_t a;"),
            ("uint32_t a;", "std::uint32_t a;"),
            ("int_fast8_t a;", "std::int_fast8_t a;"),
            ("uintptr_t a;", "std::uintptr_t a;"),
            ("size_t a;", "std::size_t a;"),
            ("ptrdiff_t a;", "std::ptrdiff_t a;"),
            ("static_cast<int>(x)", "static_cast<std::int32_t>(x)"),
            ("std::make_unsigned_t<int> z;", "std::make_unsigned_t<std::int32_t> z;"),
            ("operator unsigned int() const;", "operator std::uint32_t() const;"),
            # Left as it stands: text, a width the system chooses, a name already qualified, a member.
            ("char a;", "char a;"),
            ("long a;", "long a;"),
            ("unsigned long a;", "unsigned long a;"),
            ("long long int a;", "long long int a;"),
            ("std::size_t a;", "std::size_t a;"),
            ("::size_t a;", "::size_t a;"),
            ("v->size_t; v.size_t;", "v->size_t; v.size_t;"),
            ("char16_t a; intern b; uint c; ssize_t d;", "char16_t a; intern b; uint c; ssize_t d;"),
            ("int main(int argc, char** argv)", "int main(std::int32_t argc, char** argv)"),
        ]
        for before, after in cases:
            with self.subTest(before=before):
                body = integers(f"#include <vector>\n\n{before}\n").split("\n\n", 1)[1]
                self.assertEqual(body, f"{after}\n")

    def test_strings_comments_raw_strings_and_wordless_directives_are_untouched(self):
        text = ("#include <vector>\n#include <a/int.hpp>\n#error int is not long\n#pragma warning(disable : 4)\n"
                '// unsigned int\nconst char* s = "short int"; auto r = R"(int)"; /* int */\n')
        self.assertEqual(integers(text), text)

    def test_cstdint_and_cstddef_join_the_standard_headers_only_where_a_new_name_needs_them(self):
        self.assertEqual(integers('#include "thing.hpp"\n\n#include <vector>\n\nint a;\nsize_t b;\n'),
                         '#include "thing.hpp"\n\n#include <cstddef>\n#include <cstdint>\n#include <vector>\n\n'
                         "std::int32_t a;\nstd::size_t b;\n")
        self.assertEqual(integers("#include <cstdint>\n#include <vector>\n\nint a;\n"),
                         "#include <cstdint>\n#include <vector>\n\nstd::int32_t a;\n")
        # No standard header: a block of its own after the file's own header, or after `#pragma once`.
        self.assertEqual(integers('#include "thing.hpp"\n#include <osg/Node>\n\nint a;\n'),
                         '#include "thing.hpp"\n\n#include <cstdint>\n#include <osg/Node>\n\nstd::int32_t a;\n')
        self.assertEqual(integers("#pragma once\n\nint a;\n", "apps/openmw/mwworld/thing.hpp"),
                         "#pragma once\n\n#include <cstdint>\n\nstd::int32_t a;\n")

    def test_a_line_the_lint_exception_marks_keeps_its_keyword(self):
        text = ("#include <cstdint>\n\n"
                "static_assert(std::is_same_v<std::int32_t, int>); // NOLINT(google-runtime-int): why\n"
                "// NOLINTNEXTLINE(google-runtime-int): why\nshort s;\nint i;\n")
        self.assertEqual(integers(text), text.replace("int i;", "std::int32_t i;"))

    def test_a_type_over_two_lines_is_one_and_a_comment_inside_one_refuses_the_file(self):
        self.assertEqual(integers("#include <vector>\n\nunsigned\n    int a;\n"),
                         "#include <cstdint>\n#include <vector>\n\nstd::uint32_t a;\n")
        with self.assertRaises(Unnormalizable):
            integers("#include <vector>\n\nunsigned /* wide */ int a;\n")

    def test_a_new_header_joins_the_standard_ones_and_not_a_librarys(self):
        self.assertEqual(integers("#include <QDialog>\n#include <vector>\n\nint a;\n"),
                         "#include <QDialog>\n#include <cstdint>\n#include <vector>\n\nstd::int32_t a;\n")

    def test_a_type_inside_a_stringifying_macro_refuses_the_file(self):
        with self.assertRaises(Unnormalizable):
            integers('#include <QObject>\n\nQMetaObject::invokeMethod(this, "f", Q_ARG(int, 1));\n')
        text = '#include <QObject>\n\nconnect(a, SIGNAL(clicked()), b, SLOT(close()));\nint n;\n'
        self.assertIn("std::int32_t n;", integers(text))

    def test_it_is_idempotent_and_reaches_only_the_trees_cpp(self):
        text = "#include <vector>\n\nunsigned short a;\nint b;\nsize_t c;\n"
        once = integers(text)
        self.assertEqual(integers(once), once)
        for name in ("extern/sol/x.hpp", "components/rtx/shaders/scene.h", "driver/x.cpp", "apps/x/a.py"):
            with self.subTest(name=name):
                self.assertEqual(normalized(name, text, rules=["integers"]), text)


class IncludesTest(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.root)
        for name in ("apps/openmw/mwbase/world.hpp", "apps/openmw/mwworld/ptr.hpp", "apps/openmw/mwworld/sub/a.hpp"):
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            (self.root / name).write_text("")
        self.exists = Exists(self.root)

    def includes(self, text: str) -> str:
        return normalized(NAME, text, rules=["includes"], exists=self.exists)

    def test_another_folders_header_is_spelled_from_the_root_and_the_files_own_folder_stays_quoted(self):
        self.assertEqual(
            self.includes('#include "../mwbase/world.hpp"\n#include "./ptr.hpp"\n#include "sub/a.hpp"\n'
                          '#include "ptr.hpp"\n#include "ui_dialog.h"\n#include "../nowhere/x.hpp"\n'
                          "#include <osg/Node>\n"),
            '#include <apps/openmw/mwbase/world.hpp>\n#include "ptr.hpp"\n#include <apps/openmw/mwworld/sub/a.hpp>\n'
            '#include "ptr.hpp"\n#include "ui_dialog.h"\n#include "../nowhere/x.hpp"\n#include <osg/Node>\n')

    def test_a_path_from_the_root_is_angled_and_one_of_the_files_own_folder_quoted(self):
        self.assertEqual(
            self.includes('#include "apps/openmw/mwbase/world.hpp"\n#include <apps/openmw/mwworld/ptr.hpp>\n'
                          "#include <apps/openmw/mwbase/world.hpp>\n#include <components/missing.hpp>\n"),
            '#include <apps/openmw/mwbase/world.hpp>\n#include "ptr.hpp"\n#include <apps/openmw/mwbase/world.hpp>\n'
            "#include <components/missing.hpp>\n")

    def test_a_path_that_climbs_out_of_the_tree_stands(self):
        self.assertFalse(self.exists(PurePosixPath("apps/missing.hpp")))
        text = '#include "../../../../outside.hpp"\n'
        self.assertEqual(self.includes(text), text)


class RenamesTest(unittest.TestCase):
    """The table's own rows, on a tree where `misc/rng.hpp` and `misc/strings/lower.hpp` moved and `misc/fresh.hpp`
    stayed."""

    def setUp(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        for name in ("components/common/random/rng.hpp", "components/common/text/lower.hpp",
                     "components/misc/fresh.hpp"):
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_text("")
        self.exists = Exists(root)

    def renames(self, text: str, name: str = NAME) -> str:
        return normalized(name, text, rules=["renames"], exists=self.exists)

    def test_a_type_is_spelled_bare_and_the_rest_with_common(self):
        self.assertEqual(
            self.renames("Misc::StringUtils::CiComp a; ::Misc::NotNullPtr<int> b; Misc::StringUtils::trim(s);\n"
                         "Misc::Rng::Generator c; using namespace ::Misc::StringUtils; Misc::float16_t d;\n"
                         "Misc::swapEndiannessInplaceIf<Misc::IS_BIG_ENDIAN>(v);\n"),
            "CiComp a; NotNullPtr<int> b; Common::trim(s);\n"
            "Common::Rng::Generator c; using namespace Common; HalfFloat d;\n"
            "Common::swapEndiannessInplaceIf<Common::IS_BIG_ENDIAN>(v);\n")

    def test_what_did_not_move_stands(self):
        for text in ("Misc::Fresh a; Compiler::Misc::sign(b); Misc::signed_(c); Other::Misc::Rng::d;\n",
                     '// Misc::sign\nauto s = "Misc::sign";\n', "#include <components/misc/fresh.hpp>\n",
                     "namespace Misc {\n}\n"):
            with self.subTest(text=text):
                self.assertEqual(self.renames(text), text)

    def test_an_include_names_the_file_where_it_went(self):
        for before, now in (("<components/misc/rng.hpp>", "random/rng.hpp"),
                            ("<components/misc/float16.hpp>", "math/halffloat.hpp"),
                            ('"components/misc/hash.hpp"', "hash/hashcombine.hpp"),
                            ('"../../../components/misc/math.hpp"', "math/math.hpp")):
            with self.subTest(before=before):
                self.assertEqual(self.renames(f"#include {before}\n"), f"#include <components/common/{now}>\n")
        # Of the folder it left.
        self.assertEqual(self.renames('#include "rng.hpp"\n#include "fresh.hpp"\n', "components/misc/new.hpp"),
                         '#include <components/common/random/rng.hpp>\n#include "fresh.hpp"\n')

    def test_a_moved_file_takes_its_namespace_and_its_neighbours_along(self):
        self.assertEqual(self.renames('#include "lower.hpp"\n#include "../fresh.hpp"\n'
                                      "namespace Misc::StringUtils\n{\n}\n", "components/common/text/algorithm.hpp"),
                         '#include "lower.hpp"\n#include <components/misc/fresh.hpp>\nnamespace Common\n{\n}\n')
        self.assertEqual(self.renames("namespace Misc\n{\n}\n", "components/common/math/math.hpp"),
                         "namespace Common\n{\n}\n")
        # The declaration of another file's type stays in its namespace, and what the file itself holds does not.
        self.assertEqual(self.renames("namespace VFS\n{\n    class Manager;\n    struct File;\n}\n"
                                      "namespace VFS\n{\n    class Manager;\n    void f(Manager&);\n}\n",
                                      "components/bsa/registerarchives.hpp"),
                         "namespace VFS\n{\n    class Manager;\n    struct File;\n}\n"
                         "namespace Bsa\n{\n    class Manager;\n    void f(Manager&);\n}\n")
        # One the fork wrote there is no moved file.
        self.assertEqual(self.renames("namespace Misc {\n}\n", "components/common/math/new.hpp"),
                         "namespace Misc {\n}\n")


if __name__ == "__main__":
    unittest.main()
