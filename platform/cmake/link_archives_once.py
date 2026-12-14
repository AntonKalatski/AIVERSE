#!/usr/bin/env python3
"""Link launcher for the web dynamic Debug flavour (livepatch-web-code, docs/livepatch.md).

-sMAIN_MODULE=1 links every static archive whole (all members, to export every symbol to side modules). CMake repeats
an archive on the link line when targets depend on each other in a cycle; linked whole twice, its symbols are defined
twice. This launcher runs the link command with each archive kept at its first position only.
Usage (RULE_LAUNCH_LINK): link_archives_once.py <link command...>
"""
import os
import subprocess
import sys


def main(argv):
    seen, out = set(), []
    for arg in argv:
        if arg.endswith(".a"):
            key = os.path.normpath(arg)
            if key in seen:
                continue
            seen.add(key)
        out.append(arg)
    if not out:
        return 2
    return subprocess.call(out)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
