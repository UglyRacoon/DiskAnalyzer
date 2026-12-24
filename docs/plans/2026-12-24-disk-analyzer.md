# Disk Analyzer Implementation Plan

**Goal:** Native Windows disk space analyzer on Blood 0.0.22: folder/drive scan with progress and cancel, table + treemap + type breakdown, headless CLI, reproducible build script and exe.

**Tech Stack:** Blood 0.0.22, pkg/ui (Win32/DComp/D3D12/DirectWrite), Win32 FFI (CreateFileW, GetFileInformationByHandleEx FileIdExtdDirectoryInfo), PowerShell build script.

**Spec:** plan delivered in conversation 2026-12-24 (native UI, Russian UI, read-only, allocated/logical metrics, Win32 batched traversal, headless E2E, build.ps1).

## Global Constraints
- Windows 10/11 x64; Blood 0.0.22; no admin; read-only; no ui.desktop.
- Build: blood check, blood test, blood build diskanalyzer.main --release -o dist\DiskAnalyzer.exe.
- Ruling Phase 0: cooperative time-sliced scan in UI; folder picker in-app modal.

## Tasks
1. Core model/format/categories/treemap + tests.
2. Win32 directory reader + real-fixture tests.
3. Scan job (cooperative BFS, hardlinks, errors) + headless CLI + E2E.
4. App state/update + view-model rebuild + tests.
5. UI draw + modals + keyboard + reveal in Explorer.
6. Build scripts, README, final verification (check/lint/test, exe, E2E, perf).
