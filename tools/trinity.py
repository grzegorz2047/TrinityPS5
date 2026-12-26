#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Components by manifest: is the file the one we mean, and does it work?

    trinity.py verify [component]
    trinity.py check <component> [--level basic|title] [--report FILE]

A component's binary is never downloaded and never stored here. Its manifest (components/<name>.toml) has size
and SHA-256; local.toml has the path on this computer. What runs is a copy whose hash was checked.
"""
import argparse
import csv
import ctypes
import hashlib
import io
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time
import tomllib

ROOT = pathlib.Path(__file__).resolve().parent.parent
GIB = 1 << 30
START_FREE = {"basic": 1 * GIB, "title": 5 * GIB}  # free memory needed before a check starts
RUN_FREE = 1 * GIB  # a title run below this for two samples is stopped


class Problem(Exception):
    """Said to the user as one line, without a traceback."""


def load_component(name, root=ROOT):
    path = root / "components" / f"{name}.toml"
    if not path.is_file():
        raise Problem(f"no component '{name}' ({path.name} is missing)")
    data = tomllib.loads(path.read_text(encoding="utf-8"))
    component = data["component"]
    if not re.fullmatch(r"[0-9a-f]{64}", component["sha256"]):
        raise Problem(f"{path.name}: sha256 is not a SHA-256")
    return component, data.get("check", [])


def load_local(root=ROOT):
    path = root / "local.toml"
    return tomllib.loads(path.read_text(encoding="utf-8")) if path.is_file() else {}


def sha256_of(path):
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def verify(component, local):
    """The component's path, or a Problem that says what is wrong with it."""
    name = component["name"]
    given = local.get("components", {}).get(name)
    if not given:
        raise Problem(f"{name}: no path in local.toml ([components] {name} = ...)")
    path = pathlib.Path(given)
    if not path.is_file():
        raise Problem(f"{name}: the file in local.toml does not exist")
    size = path.stat().st_size
    if size != component["size"]:
        raise Problem(f"{name}: {size} bytes, the manifest says {component['size']}")
    found = sha256_of(path)
    if found != component["sha256"]:
        raise Problem(f"{name}: SHA-256 {found[:16]}..., the manifest says {component['sha256'][:16]}...")
    return path


def free_memory():
    if os.name == "nt":
        class Status(ctypes.Structure):
            _fields_ = [("length", ctypes.c_ulong), ("load", ctypes.c_ulong)] + [
                (n, ctypes.c_ulonglong) for n in ("total", "free", "ptotal", "pfree", "vtotal", "vfree", "ext")]
        status = Status(length=ctypes.sizeof(Status))
        if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status)):
            raise ctypes.WinError()
        return status.free
    text = pathlib.Path("/proc/meminfo").read_text()
    return int(re.search(r"MemAvailable:\s+(\d+)", text)[1]) * 1024


def running_programs():
    if os.name != "nt":
        return set()
    out = subprocess.run(["tasklist", "/fo", "csv", "/nh"], capture_output=True, text=True, errors="replace", check=True)
    return {row[0].lower() for row in csv.reader(io.StringIO(out.stdout)) if row}


def refuse_to_start(level, programs, free):
    """Why this computer must not start a check now, or None."""
    if programs & {"vmmem", "vmmemwsl"}:
        return "WSL is running; it and a title guest have crashed this kind of PC together"
    busy = sorted(p for p in programs if re.fullmatch(r"(ucl|xcl)[\w-]*\.exe", p))
    if busy:
        return f"another guest is running: {', '.join(busy)}"
    if free < START_FREE[level]:
        return f"{free / GIB:.1f} GiB of memory free, {START_FREE[level] // GIB} needed"
    return None


def stop_tree(process):
    """Stops the process we started and its children, nothing else."""
    if os.name == "nt":
        subprocess.run(["taskkill", "/t", "/f", "/pid", str(process.pid)], capture_output=True)
    else:
        process.kill()


def run_check(check, exe, work, titles, free=free_memory):
    level = check.get("level", "basic")
    result = {"name": check["name"], "level": level, "result": "failed"}
    fields = {"work": str(work), "empty": str(work / "empty")}
    (work / "empty").mkdir(exist_ok=True)
    if "title" in check:
        folder = titles.get(check["title"])
        if not folder or not pathlib.Path(folder).is_dir():
            return result | {"result": "not run", "why": f"no title '{check['title']}' in local.toml"}
        fields["title"] = str(folder)
    data = work / re.sub(r"\W+", "-", check["name"])
    data.mkdir(exist_ok=True)
    env = os.environ | {"UCL_DATA_ROOT": str(data)} | check.get("env", {})
    args = [a.format(**fields) for a in check["args"]]
    limit = check.get("seconds", 30)

    started = time.monotonic()
    out_path, err_path = data / "stdout.txt", data / "stderr.txt"
    with open(out_path, "wb") as out, open(err_path, "wb") as err:
        process = subprocess.Popen([str(exe), *args], stdout=out, stderr=err, stdin=subprocess.DEVNULL, env=env, cwd=work)
        stopped, low, lowest = None, 0, free()
        try:
            while process.poll() is None and not stopped:
                time.sleep(0.05 if time.monotonic() - started < 2 else 0.5)
                now = free()
                lowest = min(lowest, now)
                low = low + 1 if level == "title" and now < RUN_FREE else 0
                if time.monotonic() - started > limit:
                    stopped = f"no end after {limit} s"
                elif low >= 2:
                    stopped = f"only {now / GIB:.1f} GiB of memory left"
        finally:  # also on Ctrl+C: no guest is left behind
            if process.poll() is None:
                stop_tree(process)
                process.wait(20)
    text = out_path.read_text(encoding="utf-8", errors="replace")
    result |= {"exit": process.returncode, "seconds": round(time.monotonic() - started, 2),
               "lowest_free_mb": lowest >> 20}
    why = stopped
    if not why and "exit" in check and process.returncode != check["exit"]:
        why = f"exit code {process.returncode}, expected {check['exit']}"
    if not why and "exit_not" in check and process.returncode == check["exit_not"]:
        why = f"exit code {process.returncode} although this must fail"
    if not why and "stdout" in check and not re.search(check["stdout"], text, re.M):
        why = f"output does not match {check['stdout']}"
    if check.get("report"):
        found = sorted(data.glob("*/logs/report.json"))
        if found:
            result["guest_report"] = read_guest_report(found[0])
            crash = result["guest_report"]["crash"]
            why = why or (f"the guest crashed: {str(crash)[:200]}" if crash else None)
            why = why or (None if result["guest_report"]["presents"] else "no frame was presented")
        else:
            why = why or "the guest left no report"
    if why:
        last = [line for line in (err_path.read_text(encoding="utf-8", errors="replace") + text).splitlines() if line.strip()]
        return result | {"why": why, "last_lines": last[-8:]}
    return result | {"result": "passed"}


def read_guest_report(path):
    report = json.loads(path.read_text(encoding="utf-8"))
    d3d12 = report.get("d3d12") or {}
    return {"exit_code": report.get("exit_code"), "crash": report.get("crash"), "presents": d3d12.get("presents", 0),
            "backend": d3d12.get("backend"), "stubs_called": len(report.get("called_stubs") or [])}


def private_paths_out(value, local):
    """Reports get shown to others: paths of this computer become names."""
    names = [(str(pathlib.Path.home()), "<home>"), (str(ROOT), "<repo>")]
    names += [(str(v), f"<{k}>") for part in local.values() if isinstance(part, dict) for k, v in part.items()]
    text = json.dumps(value, ensure_ascii=False)
    for path, name in sorted(names, key=lambda n: -len(n[0])):
        for form in (path, path.replace("\\", "/")):
            text = text.replace(json.dumps(form, ensure_ascii=False)[1:-1], name)
    return json.loads(text)


def check_component(name, level, root=ROOT, programs=running_programs, free=free_memory):
    component, checks = load_component(name, root)
    local = load_local(root)
    path = verify(component, local)
    report = {"component": name, "commit": component["commit"], "sha256": component["sha256"],
              "when": time.strftime("%Y-%m-%d %H:%M"), "checks": []}
    print(f"{name}: size and SHA-256 as in the manifest", flush=True)
    with tempfile.TemporaryDirectory(prefix="trinity-", ignore_cleanup_errors=True) as folder:
        work = pathlib.Path(folder)
        exe = work / component["file"]
        shutil.copyfile(path, exe)
        if sha256_of(exe) != component["sha256"]:
            raise Problem(f"{name}: the file changed while it was copied")
        exe.chmod(0o755)
        for check in checks:
            own = check.get("level", "basic")
            if level == "basic" and own != "basic":
                entry = {"name": check["name"], "level": own, "result": "not run", "why": f"level {own} was not asked for"}
            elif reason := refuse_to_start(own, programs(), free()):
                entry = {"name": check["name"], "level": own, "result": "not run", "why": reason}
            else:
                entry = run_check(check, exe, work, local.get("titles", {}), free)
            report["checks"].append(entry)
            print(f"  {entry['result']:8} {entry['name']}" + (f": {entry['why']}" if "why" in entry else ""), flush=True)
    return private_paths_out(report, local)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest="command", required=True)
    one = commands.add_parser("verify", help="compare the local files with the manifests")
    one.add_argument("component", nargs="?")
    two = commands.add_parser("check", help="verify, then run the component's checks")
    two.add_argument("component")
    two.add_argument("--level", choices=("basic", "title"), default="basic")
    two.add_argument("--report", type=pathlib.Path)
    args = parser.parse_args(argv)
    try:
        if args.command == "verify":
            names = [args.component] if args.component else sorted(p.stem for p in (ROOT / "components").glob("*.toml"))
            for name in names:
                verify(load_component(name)[0], load_local())
                print(f"{name}: size and SHA-256 as in the manifest")
            return 0
        report = check_component(args.component, args.level)
    except Problem as problem:
        print(problem, file=sys.stderr)
        return 1
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    results = [c["result"] for c in report["checks"]]
    print(f"{results.count('passed')} passed, {results.count('failed')} failed, {results.count('not run')} not run")
    if "failed" in results:
        return 1
    return 0 if "passed" in results else 3  # nothing was run: that is not a success


if __name__ == "__main__":
    sys.exit(main())
