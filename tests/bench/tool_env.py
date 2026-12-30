"""Resolve external decoder/encoder/PSNR tool binaries without machine-specific paths.

Resolution order for each tool:
1. Explicit CLI argument (path or name on PATH).
2. Environment variable (CCAV1_<NAME> or <NAME>, e.g. CCAV1_AOMDEC / AOMDEC).
3. Path recorded in tests/bench/tools.lock.json, only if it exists and is executable.
4. Lookup on PATH via shutil.which.

If a required tool cannot be found, exits with a clear actionable message.
"""

import json
import os
import shutil
from pathlib import Path

LOCK_PATH = Path(__file__).resolve().parent / "tools.lock.json"
LOCK_KEYS = {"aomdec": "ref_aomdec", "aomenc": "ref_aomenc", "dav1d": "dav1d", "ffmpeg": "ffmpeg"}
ENV_NAMES = {
    "aomdec": ("CCAV1_AOMDEC", "AOMDEC"),
    "aomenc": ("CCAV1_AOMENC", "REF_AOMENC", "AOMENC"),
    "dav1d": ("CCAV1_DAV1D", "DAV1D"),
    "ffmpeg": ("CCAV1_FFMPEG", "FFMPEG"),
}


def _is_exec(p):
    return bool(p) and Path(p).is_file() and os.access(str(p), os.X_OK)


def _locked_paths():
    try:
        data = json.loads(LOCK_PATH.read_text(encoding="utf-8"))
        return {k: v["path"] for k, v in data.get("tools", {}).items() if isinstance(v, dict) and v.get("path")}
    except Exception:
        return {}


def resolve_tool(kind, explicit=None, required=True):
    if explicit:
        if _is_exec(explicit):
            return str(Path(explicit).resolve())
        found = shutil.which(str(explicit))
        if found:
            return found
        if required:
            raise SystemExit(f"Tool '{kind}' not found or not executable at: {explicit}")
        return None

    for env_name in ENV_NAMES.get(kind, ()):
        val = os.environ.get(env_name)
        if val and _is_exec(val):
            return str(Path(val).resolve())

    locked = _locked_paths().get(LOCK_KEYS.get(kind, kind))
    if locked and _is_exec(locked):
        return locked

    found = shutil.which(kind)
    if found:
        return found

    if required:
        env_hint = ENV_NAMES.get(kind, (f"CCAV1_{kind.upper()}",))[0]
        raise SystemExit(
            f"Required tool '{kind}' was not found. Install it (libaom provides aomdec/aomenc; "
            f"dav1d and ffmpeg are separate packages) and put it on PATH, pass "
            f"--{kind.replace('_', '-')} /path/to/{kind}, or set {env_hint}."
        )
    return None


def resolve_tools(kinds, args=None, require=("aomdec", "dav1d", "ffmpeg")):
    out = {}
    for kind in kinds:
        explicit = getattr(args, kind, None) if args is not None else None
        key = LOCK_KEYS.get(kind, kind)
        out[key] = resolve_tool(kind, explicit=explicit, required=(kind in require))
    return out


def default_encoder_path(repo):
    return Path(repo) / "build" / "xcode" / "sym" / "Release" / "ccAv1i"
