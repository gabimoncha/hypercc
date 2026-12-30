# Build and update hypercc

This fork is distributed as source. Follow the [Apple silicon build and test commands](macho.md) or the [upstream bootstrap procedure](build.md) for other targets. Name the final compiler `hypercc` and run it from the build directory, for example `build/hypercc --version`.

To update, rebuild from the desired revision. Self-upgrade is disabled because the original release channel distributes a different compiler. The [checksums](../checksums.txt) identify the original seed binaries only.

To remove the local build, remove the compiler and generated files you created. The cache defaults to `$XDG_CACHE_HOME/ftlc` or `~/.cache/ftlc` for compatibility. Use `FTLC_CACHE_DIR` to isolate the fork's cache and `hypercc --cache=stats` to inspect its location.
