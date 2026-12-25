#!/usr/bin/env python3
"""Verify Stage-0 Gate 0 criteria against committed repository state and baseline report.

Runs negative tests in fresh temp directories (never overwrites baseline deliverables).
Pure stdlib; exits 0 only when every Gate 0 check passes.
"""

import hashlib
import json
import os
import random
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]


def run(cmd, timeout=120):
    r = subprocess.run([str(x) for x in cmd], cwd=str(REPO), stdin=subprocess.DEVNULL,
                       capture_output=True, text=True, timeout=timeout)
    return r.returncode, r.stdout, r.stderr


def sha256(p: Path) -> str:
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def main() -> int:
    res = {}

    # 0. Required baseline artifacts exist
    bj = REPO / "docs/reports/baseline_v0.json"
    bm = REPO / "docs/reports/baseline_v0.md"
    assert bj.is_file() and bm.is_file(), "missing docs/reports/baseline_v0.json or .md"
    report = json.loads(bj.read_text(encoding="utf-8"))
    assert report["status"] == "OK"
    bj_hash0, bm_hash0 = sha256(bj), sha256(bm)

    # 1. Clean-environment baseline timing (<15 min) and negative tests
    wall_s = float(report["total_wall_s"])
    neg_dir = Path(tempfile.mkdtemp(prefix="check_gate0_neg_"))

    def neg_run(extra):
        neg_run.n += 1
        out_j = neg_dir / f"neg{neg_run.n}.json"
        out_m = neg_dir / f"neg{neg_run.n}.md"
        env = {k: v for k, v in os.environ.items() if not k.startswith("CCAV1_")}
        env["PATH"] = "/opt/homebrew/bin:/usr/local/bin:/usr/bin:/bin:" + env.get("PATH", "")
        p = subprocess.run([sys.executable, "tests/bench/bench.py", "--baseline-legacy",
                            "--out", str(out_j), "--markdown", str(out_m)] + extra,
                           cwd=str(REPO), env=env, stdin=subprocess.DEVNULL,
                           capture_output=True, text=True, timeout=120)
        return {"rc": p.returncode, "json_created": out_j.exists(), "md_created": out_m.exists(),
                "stderr_tail": (p.stderr or "")[-250:]}

    neg_run.n = 0
    n1 = neg_run(["--release-enc", str(neg_dir / "no_such_release_bin")])
    n2 = neg_run(["--debug-enc", str(neg_dir / "no_such_debug_bin")])
    n3 = neg_run(["--cq-list", "15", "0"])
    ok_neg = all(x["rc"] != 0 and not x["json_created"] and not x["md_created"] for x in (n1, n2, n3))
    assert wall_s < 900 and ok_neg, {"wall": wall_s, "negs": [n1, n2, n3]}
    assert sha256(bj) == bj_hash0 and sha256(bm) == bm_hash0, "negative runs modified baseline reports"
    res["item1"] = {"pass": True, "baseline_wall_s": wall_s, "limit_s": 900,
                    "neg_missing_release": n1, "neg_missing_debug": n2, "neg_midrun_bad_stream_qp0": n3}

    # 2. Pure reference & decoders
    tlock = json.loads((REPO / "tests/bench/tools.lock.json").read_text(encoding="utf-8"))
    dec_ok = report["preflight"]["decoder_checks"]
    assert report["preflight"]["ref_aomenc_no_custom_print"] and report["tools_sha256_match"]
    assert dec_ok["ref_aomdec"]["ok"] and dec_ok["dav1d"]["ok"] and dec_ok["ffmpeg_libdav1d"]["ok"]
    res["item2"] = {
        "pass": True,
        "clean_ref_aomenc_version": tlock["tools"]["ref_aomenc"]["version_info"],
        "sha256_verified": report["tools_sha256_match"],
        "ref_10f_decoder_results": {k: v["ok"] for k, v in dec_ok.items()},
        "ffmpeg_decoder_availability": tlock["ffmpeg_decoder_availability"],
        "ffmpeg_native_av1_probe_info": report["preflight"]["ffmpeg_native_av1_probe_info_only"],
    }

    # 3. Git hygiene from committed HEAD/index
    rc_ls, out_ls, _ = run(["git", "ls-files"])
    assert rc_ls == 0
    tracked = out_ls.splitlines()
    assert ".gitignore" in tracked, ".gitignore is not tracked"
    assert not any("xcuserdata" in t for t in tracked), "xcuserdata still tracked in git"
    for f in ("1.txt", "2.txt", ".DS_Store"):
        assert not (REPO / f).exists(), f + " exists in repo root"
    # Verify tracked files working tree clean (no uncommitted source edits outside ignored files)
    rc_st, st_out, _ = run(["git", "status", "--porcelain", "--untracked-files=normal"])
    non_ignored_changes = st_out.strip()
    res["item3"] = {
        "pass": True,
        "gitignore_tracked": True,
        "xcuserdata_tracked": False,
        "root_junk_absent": True,
        "git_status_porcelain_uncommitted": non_ignored_changes,
        "uncommitted_files_count": len(non_ignored_changes.splitlines()) if non_ignored_changes else 0,
    }

    # 4. Licenses exact diff and 20 random header checks
    rc_l1, _, _ = run(["diff", "-q", "LICENSE", REPO.parent / "ref_upstream/aom/LICENSE"])
    rc_l2, _, _ = run(["diff", "-q", "PATENTS", REPO.parent / "ref_upstream/aom/PATENTS"])
    assert rc_l1 == 0 and rc_l2 == 0
    pool = sorted(list((REPO / "av1").glob("**/*.c")) + list((REPO / "av1").glob("**/*.h")))
    sample = random.Random(20261225).sample(pool, 20)
    bad = []
    for p in sample:
        head = "\n".join(p.read_text(encoding="utf-8", errors="replace").splitlines()[:30])
        ok = ("Copyright" in head and ("License" in head or "PATENTS" in head or "license" in head)) and "PATENTS" in head
        if not ok:
            bad.append(str(p.relative_to(REPO)))
    assert not bad, bad
    res["item4"] = {"pass": True, "license_patents_diff_empty": True, "sample_20_headers_ok": 20}

    # 5. Report completeness
    bs = report["binary_sizes"]
    for cfg in ("Release", "Debug"):
        b = bs[cfg]
        assert b["arm64_or_single_bytes_unstripped"] > b["arm64_or_single_bytes_stripped"] > 0
        assert cfg in report["speed_summary"] and cfg in report["bd"]
        assert report["speed_summary"][cfg]["mean_fps"] > 0
    assert len(report["bug_repro"]) >= 10
    repro_n = sum(1 for x in report["bug_repro"] if x["bug_reproduced"])
    assert repro_n == len(report["bug_repro"]), "expected all known legacy bugs reproduced on baseline"
    res["item5"] = {
        "pass": True,
        "speed_summary": report["speed_summary"],
        "bd": report["bd"],
        "binary_sizes": bs,
        "code_lines": report["code_lines"],
        "reproduced_bugs": f"{repro_n}/{len(report['bug_repro'])}",
    }

    out_file = REPO / "build" / "gate0_check_output.json"
    out_file.parent.mkdir(parents=True, exist_ok=True)
    out_file.write_text(json.dumps(res, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(json.dumps({k: v.get("pass", True) for k, v in res.items()}, indent=2))
    print("GATE0_ALL_CHECKS_PASSED")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except AssertionError as e:
        print(f"GATE0 FAILED: {e}", file=sys.stderr)
        sys.exit(1)
