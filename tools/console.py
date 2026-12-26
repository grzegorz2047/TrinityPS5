#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Try a component on the console through the TrinityXSX app that is installed there, over FTP only.

    console.py put <component>       swaps the build in, uploads and queues the sample title; then open the app
                                     by hand
    console.py result <component>    fetches the result
    console.py restore <component>   puts the console's own build back; close the app first

Nothing is started or installed on the console by this tool. The console's own build is renamed, never deleted,
and copied to out/console first. The state file there says what is still to be undone, also after a crash here.
"""
import argparse
import ftplib
import hashlib
import io
import json
import pathlib
import re
import sys
import time

import trinity

KEPT = ".before-trinityps5"
NEW = ".new-trinityps5"


class Console:
    """The few FTP commands we need. The console's server answers DELE with 226, which ftplib.delete refuses."""

    def __init__(self, host, port):
        self.ftp = ftplib.FTP()
        self.ftp.connect(host, port, 20)
        self.ftp.login()

    def exists(self, path):
        folder, _, name = path.rpartition("/")
        rows = []
        self.ftp.cwd(folder)
        self.ftp.retrlines("LIST", rows.append)
        return any(row.split(None, 8)[-1] == name for row in rows)

    def read(self, path):
        data = bytearray()
        self.ftp.retrbinary("RETR " + path, data.extend, 1 << 17)
        return bytes(data)

    def write(self, path, data):
        self.ftp.storbinary("STOR " + path, io.BytesIO(data), 1 << 20)
        if self.read(path) != data:
            raise trinity.Problem(f"{path} reads back different")

    def rename(self, old, new):
        self.ftp.rename(old, new)

    def delete(self, path):
        self.ftp.sendcmd("DELE " + path)

    def folder(self, path):
        try:
            self.ftp.mkd(path)
        except ftplib.error_perm:
            pass  # there already

    def remove_folder(self, path):
        self.ftp.sendcmd("RMD " + path)  # refuses a folder that still holds something


def sha(data):
    return hashlib.sha256(data).hexdigest()


def queue_text(run, info):
    env = ", ".join(f'{k} = "{v}"' for k, v in info.get("env", {}).items())
    return (f'run = "{run}"\nseconds = {info["seconds"]}\nwarmup = {info["warmup"]}\n\n[[title]]\n'
            f'identity = "{info["identity"]}"\n' + (f"env = {{ {env} }}\n" if env else ""))


def put(console, info, build, title, folder, now=None):
    """`title`: the sample's files, name -> bytes."""
    state_file, target = folder / "state.json", info["file"]
    queue = info["bench"] + "/request.toml"
    if state_file.exists() or console.exists(target + KEPT):
        raise trinity.Problem("an earlier test was not undone: run restore first")
    if console.exists(info["title"]):
        raise trinity.Problem("the console has a folder with the sample's name that is not ours")
    if console.exists(queue):
        raise trinity.Problem("the console has a benchmark queue that is not ours")
    own = console.read(target)
    if sha(own) == sha(build):
        raise trinity.Problem("the console already has this build")
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "own-build.bin").write_bytes(own)
    if sha((folder / "own-build.bin").read_bytes()) != sha(own):
        raise trinity.Problem("the copy of the console's build is damaged")
    run = time.strftime("%Y%m%d-%H%M%S", now or time.gmtime())
    state_file.write_text(json.dumps({"own": sha(own), "ours": sha(build), "run": run, "title": sorted(title)}))
    console.folder(info["title"])
    for name, data in title.items():
        console.write(f"{info['title']}/{name}", data)
    console.write(target + NEW, build)
    console.rename(target, target + KEPT)
    console.rename(target + NEW, target)
    results = f"{info['bench']}/results/{run}"
    console.folder(info["bench"] + "/results")
    console.folder(results)
    console.write(queue, queue_text(run, info).encode())
    return run


def result(console, info, folder):
    state = read_state(folder)
    results = f"{info['bench']}/results/{state['run']}"
    path = f"{results}/{info['identity']}.json"
    if not console.exists(path):
        return None
    data = json.loads(console.read(path))
    (folder / f"result-{state['run']}.json").write_text(json.dumps(data, indent=2) + "\n")
    return data


def read_state(folder):
    if not (folder / "state.json").exists():
        raise trinity.Problem("no test is open")
    return json.loads((folder / "state.json").read_text())


def restore(console, info, folder):
    state, target = read_state(folder), info["file"]
    queue = info["bench"] + "/request.toml"
    if console.exists(queue) and f'run = "{state["run"]}"'.encode() in console.read(queue):
        console.delete(queue)
    if console.exists(target + KEPT):
        if sha(console.read(target + KEPT)) != state["own"]:
            raise trinity.Problem("the console's kept build is not the one we renamed; nothing was changed")
        if console.exists(target):
            if sha(console.read(target)) != state["ours"]:
                raise trinity.Problem("somebody replaced the build in the meantime; nothing was changed")
            console.rename(target, target + NEW)
        console.rename(target + KEPT, target)
    if sha(console.read(target)) != state["own"]:
        raise trinity.Problem("the console's own build is NOT back; a copy is in out/console")
    if console.exists(target + NEW):
        console.delete(target + NEW)
    if console.exists(info["title"]):
        for name in state["title"]:
            if console.exists(f"{info['title']}/{name}"):
                console.delete(f"{info['title']}/{name}")
        console.remove_folder(info["title"])
    (folder / "state.json").unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("what", choices=["put", "result", "restore"])
    parser.add_argument("component")
    args = parser.parse_args()
    try:
        component, _ = trinity.load_component(args.component)
        local = trinity.load_local()
        info, address = component.get("console"), local.get("console", {})
        if not info or not address.get("host"):
            raise trinity.Problem("no [component.console] in the manifest or no [console] host in local.toml")
        folder = trinity.ROOT / "out" / "console" / args.component
        build, title = None, {}
        if args.what == "put":
            build = trinity.verify(component, local).read_bytes()
            given = local.get("titles", {}).get("sample")
            title = {f.name: f.read_bytes() for f in sorted(pathlib.Path(given).iterdir()) if f.is_file()} if given else {}
            if not title:
                raise trinity.Problem("no files for [titles] sample in local.toml")
        console = Console(address["host"], address.get("port", 2121))
        if args.what == "put":
            print(f"queued as {put(console, info, build, title, folder)}: open {info['app']} on the console now")
        elif args.what == "restore":
            restore(console, info, folder)
            print("the console's own build is back and checked")
        else:
            data = result(console, info, folder)
            print(json.dumps(data, indent=2) if data else "no result yet")
            return 0 if data else 3
    except (trinity.Problem, OSError, EOFError, ftplib.Error) as problem:
        print(re.sub(r"\b\d+\.\d+\.\d+\.\d+\b", "<console>", f"console.py: {problem}"), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
