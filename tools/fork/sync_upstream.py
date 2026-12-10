# SPDX-License-Identifier: GPL-3.0-or-later
"""Fork maintenance: pull upstream main and every open upstream PR into this fork's main.

    python tools/fork/sync_upstream.py              # merge upstream main + all open PRs, then push
    python tools/fork/sync_upstream.py --dry-run    # only list what would be merged
    python tools/fork/sync_upstream.py --no-drafts  # skip draft PRs
    python tools/fork/sync_upstream.py --skip 41 43 # leave some PRs out
    python tools/fork/sync_upstream.py --no-push

PRs already contained in main are skipped; a PR whose branch got new commits is merged again.
Conflicts that touch only .md files (the changelog tables everyone appends to) are resolved by keeping
both sides. A conflict in any other file aborts that merge and is reported; the script carries on with
the remaining PRs.
"""
import argparse
import json
import subprocess
import sys

UPSTREAM = "MorpheusCode117/xc3-ns2-recomp"


def git(*args, check=True):
    r = subprocess.run(["git", *args], capture_output=True, text=True, encoding="utf-8")
    if check and r.returncode != 0:
        sys.exit(f"git {' '.join(args)} failed:\n{r.stdout}{r.stderr}")
    return r


def union_resolve(path):
    with open(path, encoding="utf-8", newline="") as f:
        lines = f.readlines()
    keep = [l for l in lines if not (l.startswith("<<<<<<< ") or l.rstrip("\r\n") == "=======" or l.startswith(">>>>>>> "))]
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.writelines(keep)
    git("add", path)


LIFTER_COPY = "third_party/fefw-recomp/recomp/nxrecomp/"


def lifter_warning():
    # The package bundles third_party/nxrecomp, which only receives fixes via tools/lifter/patches. A PR that edits
    # the in-repo copy under fefw-recomp does not reach players unless it is also carried as a patch (see 0005).
    touched = [f for f in git("diff", "--name-only", "HEAD^1", "HEAD").stdout.split() if f.startswith(LIFTER_COPY)]
    if touched:
        print("    ! touches the in-repo lifter copy (" + ", ".join(touched) + "): add it to tools/lifter/patches"
              " with paths rebased to recomp/nxrecomp/, or the package will not include it")


def merge(ref, msg):
    if git("merge", "--no-ff", "--no-edit", "-m", msg, ref, check=False).returncode == 0:
        lifter_warning()
        return "merged"
    files = git("diff", "--name-only", "--diff-filter=U").stdout.split()
    if files and all(f.endswith(".md") for f in files):
        for f in files:
            union_resolve(f)
        git("commit", "--no-edit")
        return "merged (kept both sides in " + ", ".join(files) + ")"
    git("merge", "--abort", check=False)
    return "CONFLICT in " + ", ".join(files) + " - skipped, resolve by hand"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--no-drafts", action="store_true")
    ap.add_argument("--no-push", action="store_true")
    ap.add_argument("--skip", type=int, nargs="*", default=[])
    a = ap.parse_args()

    if git("status", "--porcelain").stdout.strip():
        sys.exit("working tree is not clean; commit or stash first")
    if git("remote").stdout.split().count("upstream") == 0:
        git("remote", "add", "upstream", f"https://github.com/{UPSTREAM}.git")
    git("checkout", "main")
    git("pull", "--ff-only", "origin", "main")
    git("fetch", "upstream", "--tags", "+refs/heads/main:refs/remotes/upstream/main",
        "+refs/pull/*/head:refs/remotes/upstream-pr/*")

    prs = json.loads(subprocess.run(
        ["gh", "pr", "list", "-R", UPSTREAM, "--state", "open", "--limit", "200",
         "--json", "number,title,isDraft,author"], capture_output=True, text=True, encoding="utf-8", check=True).stdout)
    prs.sort(key=lambda p: p["number"])

    todo = [("upstream/main", "upstream main", "Merge upstream main")]
    for p in prs:
        n = p["number"]
        if n in a.skip or (a.no_drafts and p["isDraft"]):
            print(f"  skip #{n} {p['title']}")
            continue
        todo.append((f"upstream-pr/{n}", f"#{n} {'[draft] ' if p['isDraft'] else ''}{p['title']}",
                     f"Merge upstream PR #{n}: {p['title']}"))

    changed = False
    for ref, label, msg in todo:
        if git("merge-base", "--is-ancestor", ref, "HEAD", check=False).returncode == 0:
            print(f"  up to date  {label}")
            continue
        if a.dry_run:
            print(f"  would merge {label}")
            continue
        result = merge(ref, msg)
        changed |= result.startswith("merged")
        print(f"  {result:<10}  {label}")

    if changed and not a.no_push and not a.dry_run:
        git("push", "origin", "main")
        print("pushed main to origin")


if __name__ == "__main__":
    main()
