# Fork maintenance (semioys/xc3-ns2-recomp)

This fork runs ahead of upstream (MorpheusCode117/xc3-ns2-recomp): it merges upstream `main` and every open upstream
pull request, then publishes a community build.

## Cutting a new build

```powershell
python tools\fork\sync_upstream.py --dry-run     # what is new upstream
python tools\fork\sync_upstream.py               # merge it and push main
pwsh tools\fork\release.ps1 -Version 0.0.4       # bump, tag, build, package, publish the GitHub release
```

- `sync_upstream.py` skips PRs that are already in `main` and merges a PR again when its branch got new commits.
  Conflicts in `.md` files only (the shared changelog tables) are resolved by keeping both sides. A conflict in code
  aborts that one PR and is reported; resolve it by hand (`git merge upstream-pr/<n>`) or pass `--skip <n>`.
  `--no-drafts` leaves draft PRs out.
- If it prints `touches the in-repo lifter copy`, the PR edited `third_party/fefw-recomp/recomp/nxrecomp`, which the
  package does not ship. Carry the same diff as `tools/lifter/patches/000N-*.patch` with paths rebased to
  `recomp/nxrecomp/` (as 0005 does for upstream PR #18).
- `release.ps1 -NoPublish` builds the zip without tagging remotely or creating the release.
- Shader translator: its build is not reproducible (6 of its files differ on every publish), and the launcher
  re-translates every shader when their hash changes. `release.ps1` therefore keeps the published translator in
  `D:\Games\dist\spirv_harness-snapshot` (keyed by the git tree of `third_party/fefw-recomp/tools/shaders`) and reuses
  it while those sources are unchanged, so updating players keep their shader cache. Do not delete that folder: a
  rebuilt translator makes every player re-translate once. It was seeded with the translator shipped in 0.0.3.

## PRs reverted in this fork

| PR | why | when to look again |
|---|---|---|
| #34 (render_quality / lock_render_size floor on 3.0.0) | froze the 3D scene for 1-3 s in the field and in battle (DLSS DLAA, `native` + `lock_render_size = 1`, RTX 5070); bisected, see commit 6b51ade | `sync_upstream.py` treats the merged-then-reverted PR as up to date; if its author pushes new commits, only those are merged, so check whether they fix the freeze before releasing |

## One-time machine setup (already done on this PC)

- Toolchain via winget: PowerShell 7, LLVM, CMake, Ninja, Zig, Vulkan SDK 1.4.363.0, .NET SDK 10, Node LTS, Rustup;
  Visual Studio 18 with MSVC; `C:\vcpkg` with `libvorbis:x64-windows-static libvpx:x64-windows-static`;
  FFmpeg 9.1 shared GPL build in `D:\Games\ffmpeg`.
- `D:\Games\xc3-env.local.ps1` puts it all on `PATH` (the repo's `xc3-env.ps1` assumes VS 2022 Build Tools).
- `third_party\nxrecomp`: the tarball pinned in `deps.lock.json` is gone upstream (404). It was rebuilt from the
  official 0.0.2 package (`third_party/nxrecomp/recomp/include` + `tools/python/Lib/site-packages/{nxrecomp,games}`);
  patches 0001-0004 were already in it.
- Ryujinx sources: `setup_ryujinx.ps1 -Ryubing <extracted archive>` (Windows tar cannot unpack the archive).
