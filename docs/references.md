# References

## VISE

- [VISE repository](https://github.com/letilav0/VISE) provides the plugin host, SDK and Luau integration.
- [VISE releases](https://github.com/letilav0/VISE/releases) provides runner downloads. Trunk Stash Combiner was used with VISE 0.7.1 on game build 1.0.2.1.
- [Vendored headers](../third_party/vise/include/) declare ABI 1.11. The original snapshot did not record an upstream commit. Preserve the [license](../third_party/vise/LICENSE) and record the revision here when updating.

## Trunk Stash Combiner

- [Planner](../mods/trunk-stash-combiner/src/combiner_core.cpp) models per-category limits, partial transfers and conservation checks.
- [Inventory bindings](../mods/trunk-stash-combiner/src/scarlett_inventory.cpp) depend on game build 1.0.2.1. Recheck native argument order, GUID layout and address checks before supporting a different build.
- [Transfer regression test](../mods/trunk-stash-combiner/tests/inventory_transfer_tests.cpp) checks the argument positions behind the 1.1.0 crash.

## Adding a reference

Include the project link, relevant version or revision, and what it helps explain. If you redistribute code, include its license and identify the files it covers.
