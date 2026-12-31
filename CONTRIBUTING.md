# Contributing to GTA VI Mods

Start with [compatibility and installation](README.md#compatibility). Search existing issues and keep each report or pull request focused on one problem in offline story mode.

## Reporting issues

- **[Bug report](.github/ISSUE_TEMPLATE/bug_report.md)**. Identify the affected area (Trunk Stash Combiner, Money Uncap, Phone Do Not Disturb or shared settings). Include the Mod name, version or commit and package layout, Windows build, GTA VI build, VISE and runner versions, other plugins and relevant overrides where applicable. Give numbered steps from a known starting state, expected and actual results, frequency and any checks you tried. For Trunk, give bag contents, free space and dry-run state. For Money, include the balance, tier and protection setting. For Phone, specify the alert type and mute settings.
- **[Feature request](.github/ISSUE_TEMPLATE/feature_request.md)**. Show a concrete scenario, what happens today, the desired outcome and how to test it. Describe alternatives and what should stay unchanged. Discuss broad changes before coding.

Remove tokens, account IDs, usernames and local paths. Share only short sanitized excerpts. Omit saves, dumps, binaries, game files and private artwork.

## Security

For vulnerabilities, use GitHub's private **Report a vulnerability** option if available. Otherwise ask for a private contact without disclosing details. Keep security reports out of public issues and PRs.

## Pull requests

Branch from current `main`. Link the issue if one exists and use the [PR checklist](.github/pull_request_template.md). Explain the behavior change, scope, risks and rollback steps. Separate unrelated formatting or dependency updates.

Keep each mod independently buildable. Test all three when changing `common/`. Cover settings migration and save compatibility where relevant. Update the affected mod guide and compatibility table. For a new mod, follow the [registration steps](README.md#for-developers) and [guide template](docs/MOD_README_TEMPLATE.md).

Run these offline checks from the repository root in a fresh x64 Visual Studio Developer PowerShell with MSVC C++20, CMake 3.24+ and Ninja. Use an empty build directory. No game installation is required.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure --no-tests=error
```

Record commands, results and untested cases. For documentation changes, verify links and examples. Back up saves before any optional offline story checks.

Submit original code under the [MIT license](LICENSE). Preserve the [VISE notice](third_party/vise/LICENSE). Identify the source, license and redistribution rights for any third-party material. Leave out anything you lack permission to share.
