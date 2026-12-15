RmlUi 6.3 (https://github.com/mikke89/RmlUi), MIT license (LICENSE.txt).
Vendored: Include/ (without the Lottie and SVG plugin headers), Source/Core (without FontEngineDefault/FreeType),
Source/Debugger, LICENSE.txt. Upstream CMakeLists.txt files are dropped except the unused ones in
Source/Core/Elements and Source/Core/Layout; the engine's root CMakeLists.txt builds the sources.
The font engine is provided by engine/ui (stb_truetype).
Also vendored: Source/Lua + Include/RmlUi/Lua (the Lua plugin), built as aiverse_rmlui_lua against third_party/lua.
Local changes (marked "AIVERSE" in the code, except the Lua loader):
- Source/Lua/Interpreter.cpp loads scripts in text mode only (luaL_loadbufferx(..., "t")):
  precompiled Lua bytecode can't be checked and may crash the VM, so game content can't ship it.
- Source/Core/Element.cpp + Source/Core/ElementMeta.h: like HTML, a new `style` attribute replaces the previous one.
  ElementMeta remembers what the last attribute set (properties, custom properties, var() shorthands); a new value
  removes the ones it no longer lists, removing the attribute removes all of them. Properties set through the
  style API are kept.
- Source/Lua/ElementStyleProxy.cpp: like the DOM, assigning an empty string to element.style.<name> removes the
  inline property (it used to fail to parse and keep the old value).
