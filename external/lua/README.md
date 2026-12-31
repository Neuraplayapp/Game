# Lua 5.4.7 (vendored for L10a scripting)

Source: https://www.lua.org/ftp/lua-5.4.7.tar.gz (official release tarball).
Files: the contents of `lua-5.4.7/src/` except the standalone interpreter
sources `lua.c` and `luac.c`; compiled as the static library `lua_static`.
Licence: MIT, Copyright (c) 1994-2024 Lua.org, PUC-Rio (see upstream README /
doc/readme.html in the tarball).

The engine never uses the stock `luaL_openlibs`: `src/script_runtime.cpp` opens
only base, string, table and math and removes `dofile`, `loadfile` and
`collectgarbage`, so scripts have no file, network, process or debug access.
