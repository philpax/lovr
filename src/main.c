#include "api/api.h"
#include "core/os.h"
#include "util.h"
#include "boot.lua.h"
#if !defined(LOVR_DISABLE_HEADSET) && !defined(EMSCRIPTEN)
#include "headset/headset_ops.h"
#endif
#include <lualib.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>

#ifdef LOVR_LUAU_CODEGEN
// A project sets t.luau.native = false to stay interpreted, t.luau.debug = true to log what gets compiled, and
// t.luau.threshold and t.luau.budget to tune.  A function is hot once its calls and loop iterations reach the threshold, and
// the budget is the number of bytecode instructions compiled to native code between two frames.
#define LUAU_HOT_THRESHOLD 10000
#define LUAU_HOT_QUEUE_CAPACITY 256
#define LUAU_PROMOTION_BUDGET 500

static struct {
  size_t budget; // Zero when native code is off
  bool debug;
} native;

static void logNative(lua_State* L, int level, const char* format, ...) {
  va_list args;
  va_start(args, format);
  luax_vlog(L, level, "LUAU", format, args);
  va_end(args);
}

static int checkSetting(lua_State* L, const char* name, int fallback, int minimum) {
  lua_getfield(L, 1, name);
  int value = lua_isnil(L, -1) ? fallback : (int) lua_tointeger(L, -1);
  luax_check(L, (lua_isnil(L, -1) || lua_type(L, -1) == LUA_TNUMBER) && value >= minimum, "t.luau.%s must be a number, at least %d", name, minimum);
  lua_pop(L, 1);
  return value;
}

// boot.lua calls this with t.luau after conf.lua runs and before any module or main file loads, because only functions loaded
// afterwards are counted.  A CPU that the code generator doesn't support leaves the state interpreted.
static int l_configureLuau(lua_State* L) {
  if (!lua_istable(L, 1)) return 0; // t.luau = false
  lua_getfield(L, 1, "native");
  bool enabled = lua_isnil(L, -1) || lua_toboolean(L, -1);
  lua_getfield(L, 1, "debug");
  native.debug = lua_toboolean(L, -1);
  lua_pop(L, 2);
  if (!enabled) return 0;

  int threshold = checkSetting(L, "threshold", LUAU_HOT_THRESHOLD, 0);
  int budget = checkSetting(L, "budget", LUAU_PROMOTION_BUDGET, 1);

  if (luax_setluauoptions_scoped(L, 2, LUAU_NATIVE_TIERED) && luax_setluautierup(L, threshold, LUAU_HOT_QUEUE_CAPACITY)) {
    // A thread has no frames to promote between, and its code runs off the main thread, so it compiles everything at load.
    luax_setluauthreadoptions(2, LUAU_NATIVE_ALL);
    native.budget = budget;
    if (native.debug) logNative(L, LOG_INFO, "compiling hot functions to native code");
  } else if (native.debug) {
    logNative(L, LOG_INFO, "native code is unavailable, interpreting");
  }

  return 0;
}
#endif

bool step(void* arg) {
  lua_State* T = arg;

  if (luax_resume(T, 0) == LUA_YIELD) {
    return true;
  }

  if (lua_type(T, 1) == LUA_TSTRING && !strcmp(lua_tostring(T, 1), "restart")) {
    return false;
  } else {
    int status = lua_tointeger(T, 1);
#if !defined(LOVR_DISABLE_HEADSET) && !defined(EMSCRIPTEN)
    lovrHeadsetWillExit();
#endif
    lovrSetLogCallback(NULL, NULL);
    luax_close(T);
    os_destroy();
    exit(status);
    return false;
  }
}

int main(int argc, char** argv) {
  os_init();

  for (;;) {
    lua_State* L = luaL_newstate();
    luax_setmainthread(L);
    luaL_openlibs(L);
    luax_preload(L);

    lua_newtable(L);
    static Variant cookie;
    luax_pushvariant(L, &cookie);
    lua_setfield(L, -2, "restart");
#ifdef LOVR_LUAU_CODEGEN
    memset(&native, 0, sizeof(native));
    luax_setluauthreadoptions(0, LUAU_NATIVE_NONE);
    lua_pushcfunction(L, l_configureLuau);
    lua_setfield(L, -2, "configureLuau");
#endif
    for (int i = 0; i < argc; i++) {
      lua_pushstring(L, argv[i]);
      lua_rawseti(L, -2, i);
    }
    lua_setglobal(L, "arg");

    lua_pushcfunction(L, luax_getstack);
    int status = luax_loadbufferx(L, (const char*) etc_boot_lua, etc_boot_lua_len, "@boot.lua", NULL);
    if (status != 0 || lua_pcall(L, 0, 1, -2)) {
      os_open_console();
      fprintf(stderr, "%s\n", lua_tostring(L, -1));
      os_destroy();
      return 1;
    }

    lua_State* T = lua_tothread(L, -1);
    lovrSetLogCallback(luax_vlog, T);

#ifdef EMSCRIPTEN
    os_set_emscripten_loop(step, T);
    return 0;
#else
    for (;;) {
      if (step(T)) {
#ifdef LOVR_LUAU_CODEGEN
        if (native.budget > 0) {
          int count = luax_promoteluau(L, native.budget);
          if (count > 0 && native.debug) logNative(L, LOG_INFO, "compiled %d hot functions to native code", count);
        }
#endif
        os_sleep(0.);
      } else {
        luax_checkvariant(T, 2, &cookie);
        if (cookie.type == TYPE_OBJECT) memset(&cookie, 0, sizeof(cookie));
        lovrSetLogCallback(NULL, NULL);
        luax_close(L);
        break;
      }
    }
#endif
  }
}
