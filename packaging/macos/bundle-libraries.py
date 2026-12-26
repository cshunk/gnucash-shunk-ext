#!/usr/bin/env python3
"""bundle-libraries.py <app> <build's install folder> <libraries' folder>

Copies the libraries that the programs in the app use into it, makes them refer to each other inside the
app, and signs all but the app's main program, which is signed with the app. Written 2026-12-24 for gnucash-shunk-ext. GPL, version 2 or later.
"""
import os, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

app, inst, prefix = (os.path.realpath(path) for path in sys.argv[1:4])
resources = app + "/Contents/Resources"
main = app + "/Contents/MacOS/gnucash-shunk-ext"
MAGIC = (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe")


def run(*command):
    return subprocess.run(command, check=True, capture_output=True, text=True).stdout


def is_program(path):
    if os.path.islink(path) or not os.path.isfile(path):
        return False
    with open(path, "rb") as file:
        return file.read(4) in MAGIC


def programs():
    return [os.path.join(folder, name) for folder, _, names in os.walk(app) for name in names
            if is_program(os.path.join(folder, name))]


def inside(name):
    """Where a library that is in one of the two folders goes in the app, relative to Resources."""
    for root in (inst, prefix):
        if name.startswith(root + "/"):
            return name[len(root) + 1:]
    return None


done, pending = {}, programs()
while pending:
    following = []
    for path in pending:
        used = [line.strip().split(" (")[0] for line in run("otool", "-L", path).splitlines()[1:]]
        done[path] = [name for name in used if inside(name)]
        for name in done[path]:
            target = os.path.join(resources, inside(name))
            if not os.path.exists(target):
                os.makedirs(os.path.dirname(target), exist_ok=True)
                shutil.copy(os.path.realpath(name), target)
                os.chmod(target, 0o755)
                following.append(target)
    pending = following


def relocate(path):
    command = ["install_name_tool"]
    for name in set(done[path]):
        command += ["-change", name, "@executable_path/../Resources/" + inside(name)]
    if path.startswith(resources):
        command += ["-id", "@executable_path/../Resources/" + os.path.relpath(path, resources)]
    lines = run("otool", "-l", path).splitlines()
    for index, line in enumerate(lines):
        if line.strip() == "cmd LC_RPATH":
            command += ["-delete_rpath", lines[index + 2].strip()[len("path "):].rsplit(" (offset", 1)[0]]
    if len(command) > 1:
        run(*command, path)
    # Signing the main program would also check the others, which may be changing at that moment.
    if path != main:
        run("codesign", "--force", "--sign", "-", path)


with ThreadPoolExecutor(4) as pool:
    list(pool.map(relocate, done))

left = [(path, line.strip()) for path in programs() for line in run("otool", "-L", path).splitlines()[1:]
        if inside(line.strip()) or "@rpath" in line]
if left:
    sys.exit("Still refers to files outside the app: %s" % left[:5])
print("%d programs and libraries" % len(done))
