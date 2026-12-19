# BAR native simulation tooling (GPL v2 or later).
"""Clearing an exporter's output folder without reaching another tree through a link.

shutil.rmtree never follows a link inside the folder it removes; what it does follow is
a link ABOVE that folder. A data folder reached through one (a worktree's
sim/data.nosync -> the main checkout's, _recovery/<export>/sim/data.nosync/vfs -> the
real vfs, sim/data.nosync/variants/<v>/vfs -> ../../vfs) would have the shared files
removed (VFS-WIPE, 2026-12-03). So `clear` refuses a folder whose path goes through a
link, and removes a link given as the folder itself alone, never what it leads to.
"""
import os
import shutil

# macOS's own links at the top (/tmp -> private/tmp ...): the system's, not a data tree's
SYSTEM_LINKS = ("/tmp", "/var", "/etc")


def through_link(path):
    """The first folder above `path` that is a link (not one of SYSTEM_LINKS), or ""."""
    path = os.path.abspath(path)
    parts = path.split(os.sep)[1:-1]
    at = ""
    for part in parts:
        at = at + os.sep + part
        if at not in SYSTEM_LINKS and os.path.islink(at):
            return at
    return ""


def clear(path, ignore_errors=False):
    """Removes `path` (an exporter's own output) so it can be written anew. A link at
    `path` is removed alone. A path that goes through a link is refused (SystemExit):
    what would be removed is in another tree than the one given."""
    path = os.path.abspath(path)
    link = through_link(path)
    if link:
        raise SystemExit("refusing to clear %s: %s is a link to %s, so this would remove files of "
                         "another tree; give the real folder (%s) to write there"
                         % (path, link, os.path.realpath(link), os.path.realpath(path)))
    if os.path.islink(path):
        os.unlink(path)
    elif os.path.isdir(path):
        shutil.rmtree(path, ignore_errors=ignore_errors)
    elif os.path.lexists(path):
        os.unlink(path)
