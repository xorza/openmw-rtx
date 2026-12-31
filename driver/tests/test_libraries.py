import unittest

from driver.libraries import Library, graph, symbols, upward_calls, within

GRAPH = """\
low;components/low;fork;/b/liblow.a
headers;components/headers;fork;;low
middle;components/middle;fork;/b/libmiddle.a;headers
high;components/high;fork;/b/libhigh.a;middle
beside;components/beside;fork;/b/libbeside.a;low
"""


class LibrariesTest(unittest.TestCase):
    def test_the_graph_is_read_and_followed_through_headers_alone(self):
        libraries = graph(GRAPH)
        self.assertEqual(libraries["low"], Library("/b/liblow.a", ()))
        self.assertEqual(libraries["headers"], Library("", ("low",)))
        self.assertEqual(within(libraries, "low"), {"low"})
        self.assertEqual(within(libraries, "high"), {"high", "middle", "headers", "low"})

    def test_a_symbol_is_an_archives_own_unless_it_is_weak(self):
        listing = ("libx.a[one.o]:\n_own T 0 1a\n_table R 10 8\n_inline W 0 4\n_far U 0 0\n"
                   "\nlibx.a[two.o]:\n_own U\n_near U\n")
        self.assertEqual(symbols(listing), ({"_own", "_table"}, {"_far", "_near"}))

    def test_a_call_up_or_aside_is_named_and_a_call_down_is_not(self):
        def calls(**listings: str) -> list[str]:
            return upward_calls(graph(GRAPH), listings)

        self.assertEqual(calls(low="_f T 0 1", high="_f U"), [])
        self.assertEqual(calls(low="_f U", high="_f T 0 1"),
                         ["low: calls _f of high, which it does not depend on"])
        self.assertEqual(calls(beside="_f U", middle="_f T 0 1"),
                         ["beside: calls _f of middle, which it does not depend on"])
        # One within reach defines it too, so the call is that one's; and what no library of the graph defines, or
        # defines weakly alone, is nobody's.
        self.assertEqual(calls(low="_f T 0 1", beside="_f U", high="_f T 0 1"), [])
        self.assertEqual(calls(low="_g U\n_f U", high="_f W 0 1"), [])
