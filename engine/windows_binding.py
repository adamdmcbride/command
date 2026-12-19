"""Stage the Windows binding from godot-cpp 7d69bf214ce5f4bd2a75ce9047f606bdd536e679."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

SOURCE = "38e047a3d30216a78ba1bcfb3e31159bde35ff054ceaf9c593204ef3c2e7d4f0"
PATCHED = "90d9842031e9a0dea0a9214161a41a4a7a606e756ef37fc95f5ef0230865afb2"
API = "c0be5e2f1eaf3243e32acaf7bce04c591bcae6a6cab1246c446db9c6e3e81af5"
PATCH = Path(__file__).with_name("binding-lifetime.patch")


def files(root):
    # Only CMake inputs are copied. Never traverse a developer's .git or builds.
    def visit(path):
        if path.is_symlink() or getattr(path, "is_junction", lambda: False)():
            raise ValueError(f"unexpected link: {path}")
        if path.is_dir():
            for child in sorted(path.iterdir(), key=lambda p: p.name):
                if child.name != "__pycache__":
                    yield from visit(child)
        elif path.is_file():
            yield path.relative_to(root)
        else:
            raise ValueError(f"missing input: {path}")
    for name in ("CMakeLists.txt", "LICENSE.md", "binding_generator.py", "build_profile.py",
                 "doc_source_generator.py", "make_interface_header.py", "cmake", "include",
                 "src", "gdextension", "natvis"):
        yield from visit(root / name)


def digest(root):
    h = hashlib.sha256()
    for rel in files(root):
        h.update(rel.as_posix().encode() + b"\0")
        h.update(hashlib.sha256((root / rel).read_bytes()).digest())
    return h.hexdigest()


def prepare(src, api, dest):
    # Git for Windows can check out this text file as CRLF. Pin and apply the same LF bytes.
    delta = PATCH.read_bytes().replace(b"\r\n", b"\n")
    if hashlib.sha256(delta).hexdigest() != "dc9f56213dbce72714e3b199e46ab7e4154c6eb39cc1f17f9e81ef5bd903ff4d":
        raise ValueError("unexpected class-name patch")
    if hashlib.sha256(api.read_bytes()).hexdigest() != API:
        raise ValueError("expected the pinned 4.8 extension API")
    if dest.resolve().is_relative_to(src.resolve()):
        raise ValueError("binding output inside dependency")
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        work = Path(tmp) / "src"
        for rel in files(src):
            target = work / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes((src / rel).read_bytes())
        if digest(work) != SOURCE:
            raise ValueError("unrecognized godot-cpp source")
        subprocess.run(["patch", "--no-backup-if-mismatch", "-F0", "-s", "-f", "-p1"], cwd=work, input=delta, check=True)
        if digest(work) != PATCHED:
            raise ValueError("unexpected patched binding")
        if dest.is_symlink() or getattr(dest, "is_junction", lambda: False)() or (dest.exists() and digest(dest) != PATCHED):
            raise ValueError("refusing to overwrite a changed binding copy")
        if not dest.exists():
            work.rename(dest)


if __name__ == "__main__":
    prepare(*(Path(s) for s in sys.argv[1:]))
