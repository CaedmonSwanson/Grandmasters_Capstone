#!/usr/bin/env python3
"""List the talk's pages (or the second display's companions) for the program.

  talk_registry.py TYPE NAME HEADER OUT.c FILE.c ...

Looks in each FILE for definitions at the start of a line, "const TYPE symbol = {" or
"TYPE symbol = {" (a page whose load() sets its own length is not const), and writes
OUT.c: the array NAME_list of pointers to them, sorted by name and ended by NULL, and
NAME_count. The Makefiles run it before every build with the files they compile, so a
page or a companion exists for the program as soon as its file does, and nobody edits a
shared list. A symbol defined twice stops the build with both file names. OUT.c is
rewritten only when its text changes, so a build that changes no page compiles nothing.

Used on the Mac and on both Pis at build time (CONTRACT.md 4.2). Standard library only.
"""
from pathlib import Path
import re
import sys


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    kind, name, header, out = sys.argv[1:5]
    pattern = re.compile(r"(?m)^(const\s+)?" + re.escape(kind) + r"\s+(\w+)\s*=")
    found, constant = {}, {}
    for source in sys.argv[5:]:
        for qualifier, symbol in pattern.findall(Path(source).read_text()):
            if symbol in found:
                sys.exit("talk_registry: %s is defined in %s and in %s" % (symbol, found[symbol], source))
            found[symbol], constant[symbol] = source, bool(qualifier)
    symbols = sorted(found)
    lines = ["/* Written by tools/talk_registry.py from the files the Makefile compiles. Do not edit. */",
             '#include "%s"' % header, "#include <stddef.h>"]
    lines += ["extern %s%s %s;   /* %s */" % ("const " if constant[symbol] else "", kind, symbol, found[symbol])
              for symbol in symbols]
    lines += ["const %s *const %s_list[] = {" % (kind, name)]
    lines += ["    &%s," % symbol for symbol in symbols]
    lines += ["    NULL", "};", "const int %s_count = %d;" % (name, len(symbols)), ""]
    text = "\n".join(lines)
    target = Path(out)
    if not target.exists() or target.read_text() != text:
        target.write_text(text)
        print("talk_registry: %s lists %d %s" % (out, len(symbols), kind))


if __name__ == "__main__":
    main()
