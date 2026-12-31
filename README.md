# GTA VI Mods

Unofficial mods for offline single-player GTA VI. Each mod has its own release version, configuration, and installation guide.

## Mods

[Trunk Stash Combiner](mods/trunk-stash-combiner/) lets you top up loot categories when every trunk bag slot is taken. Press **F9** to preview and **F8** to pack. Targets game build `1.0.2.1` with VISE.

## Build on Windows

Use an x64 Visual Studio developer shell with C++20, Ninja and CMake 3.24 or newer. The VISE headers are included. The offline tests run without game files.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
cmake --build build
ctest --test-dir build --output-on-failure
cmake --build build --target package_trunk_bag_combiner
```

The ZIP appears under `build/`. Extract it into the runner's `packages/` directory. Read the mod guide before using it on a save.

## Contributing

- Add new mods under `mods/<name>/` with their own README and tests. Register CMake projects using `add_subdirectory` at the root. Give each target a unique name.
- Add links to other projects and technical notes in [References](docs/references.md). Keep reusable dependencies and their original licenses under `third_party/`.
- Keep game files, saves, local logs and compiled artifacts out of Git. Publish binaries separately as release assets.
- Before releasing a mod, run its offline tests, inspect the ZIP contents and test the packaged build in-game with a backup save. Document the game and VISE versions tested.

## License

Original code uses the [MIT license](LICENSE). The bundled VISE SDK has its [own MIT notice](third_party/vise/LICENSE).
