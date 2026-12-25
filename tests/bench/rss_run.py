#!/usr/bin/env python3
"""Run one child process in same process group and record exact wall time and max RSS.

Exit code 0 means measurement completed (child exit code is stored in JSON).
Outer caller kills the whole process group on timeout, killing both wrapper and child.
"""

import json
import os
import sys
import time


def main():
    out_path = sys.argv[1]
    cmd = sys.argv[2:]
    t0 = time.monotonic()
    pid = os.fork()
    if pid == 0:
        try:
            os.execvp(cmd[0], cmd)
        except Exception as exc:
            os.write(2, ("exec failed: %s\n" % exc).encode("utf-8", errors="replace"))
            os._exit(127)
    _, status, ru = os.wait4(pid, 0)
    wall = time.monotonic() - t0
    if os.WIFSIGNALED(status):
        rc = -os.WTERMSIG(status)
    elif os.WIFEXITED(status):
        rc = os.WEXITSTATUS(status)
    else:
        rc = status
    rss_bytes = ru.ru_maxrss if sys.platform == "darwin" else ru.ru_maxrss * 1024
    with open(out_path, "w") as f:
        json.dump(
            {
                "child_rc": rc,
                "wall_s": wall,
                "max_rss_bytes": rss_bytes,
                "user_s": ru.ru_utime,
                "sys_s": ru.ru_stime,
            },
            f,
        )
    sys.exit(0)


if __name__ == "__main__":
    main()
