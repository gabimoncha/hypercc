# Targets

These backends come from upstream FTLC. Its test results and release status describe the upstream compiler. Verify each hypercc build on your target.

| Target | Backend |
|---|---|
| x86-64 Linux | [x64-linux](targets/x64-linux.md) |
| arm64 Linux | [a64-linux](targets/a64-linux.md) |
| Apple silicon | [a64-macos](targets/a64-macos.md) |
| arm64 iOS and Simulator | [Native C objects](macho.md) |
| Windows x64 | [x64-windows](targets/x64-windows.md) |
| WebAssembly (WASI) | [WASI](targets/wasm.md) |

Use the [source build](install.md) for each target. The Apple silicon compiler can also emit native C objects for the two iOS platforms with `--emit-macho`.
