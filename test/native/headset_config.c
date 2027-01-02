#include "test.h"
#define LOVR_DISABLE_TASK
#include "../../src/api/api.c"
#define luax_yieldjob(...) 0
#undef luax_register
#undef luax_registertype
#define luax_register(L, functions) registerHeadsetMethods(L)
#define luax_registertype(L, type) ((void) (L))
static void registerHeadsetMethods(lua_State* L);
#include "../../src/api/l_headset.c"
#include <lualib.h>

static HeadsetConfig captured;
static unsigned initCount;
static HeadsetRecenterStatus recenterStatus;
static bool recenterResult;
static unsigned recenters;
static HeadsetResolutionInfo resolutionInfo;
static bool infoResult, setResult, rejectNonunit;
static unsigned infoCalls, setCalls;
static float scale;
static bool connected, connectionResult;
static unsigned connectionCalls;
static lua_State* bootState;

static void recordBootEvent(const char* event) {
  if (!bootState) return;
  lua_getglobal(bootState, "events");
  int count = luax_len(bootState, -1);
  lua_pushstring(bootState, event);
  lua_rawseti(bootState, -2, count + 1);
  lua_pop(bootState, 1);
}

static void registerHeadsetMethods(lua_State* L) {
  lua_pushcfunction(L, l_lovrHeadsetConnect);
  lua_setfield(L, -2, "connect");
  lua_pushcfunction(L, l_lovrHeadsetResolveSupersample);
  lua_setfield(L, -2, "_resolveSupersample");
  lua_pushcfunction(L, l_lovrHeadsetRecoverSupersample);
  lua_setfield(L, -2, "_recoverSupersample");
}

bool lovrHeadsetConnect(void) {
  connectionCalls++;
  recordBootEvent("connect");
  connected = connectionResult;
  return connected || lovrSetError("headset unavailable");
}

bool lovrHeadsetGetResolutionInfo(HeadsetResolutionInfo* info) {
  infoCalls++;
  *info = connected ? resolutionInfo : (HeadsetResolutionInfo) { 0 };
  return infoResult || lovrSetError("resolution info failed");
}

bool lovrHeadsetSetSupersample(float value) {
  setCalls++;
  scale = value;
  return (setResult && (!rejectNonunit || value == 1.f)) || lovrSetError("supersample set failed");
}

HeadsetRecenterStatus lovrHeadsetGetRecenterStatus(void) { return recenterStatus; }
const char* lovrHeadsetGetRecenterSpace(void) { return "standing"; }
bool lovrHeadsetRecenter(void) {
  recenters++;
  return recenterResult || lovrSetError("Headset recenter: runtime operation failed");
}

bool lovrHeadsetInit(HeadsetConfig* config) {
  captured = *config;
  initCount++;
  return true;
}

void lovrHeadsetDestroy(void) {
  lovrFree(captured.extensions);
  captured.extensions = NULL;
}

static bool parse(const char* script, HeadsetBackend backend, bool connect, const char* extensions, size_t length) {
  lua_State* L = luaL_newstate();
  CHECK(L);
  luaL_openlibs(L);
  lua_pushcfunction(L, luaopen_lovr_headset);
  lua_setglobal(L, "openHeadset");
  memset(&captured, 0, sizeof(captured));
  initCount = 0;
  bool success = luax_loadbufferx(L, script, strlen(script), "headset config", "t") == 0 && lua_pcall(L, 0, 1, 0) == 0;
  if (!success) fprintf(stderr, "%s\n", lua_tostring(L, -1));
  if (success) {
    lua_setfield(L, LUA_REGISTRYINDEX, "_lovrconf");
    lua_getglobal(L, "openHeadset");
    success = lua_pcall(L, 0, 1, 0) == 0;
    if (!success) fprintf(stderr, "%s\n", lua_tostring(L, -1));
  }
  bool matches = success && initCount == 1 && captured.backend == backend && captured.connect == connect;
  if (matches && extensions) {
    matches = captured.extensionCount == 2 && captured.extensions && !memcmp(captured.extensions, extensions, length);
  } else if (matches) {
    matches = captured.extensionCount == 0 && captured.extensions == NULL;
  }
  luax_close(L);
  CHECK(matches);
  return true;
}

static bool defaults(void) {
  CHECK(parse("return nil", HEADSET_BACKEND_OPENXR, true, NULL, 0));
  CHECK(parse("return {}", HEADSET_BACKEND_OPENXR, true, NULL, 0));
  CHECK(parse("return { headset = {} }", HEADSET_BACKEND_OPENXR, true, NULL, 0));
  CHECK(parse("return { headset = false }", HEADSET_BACKEND_OPENXR, true, NULL, 0));
  return true;
}

static bool backends(void) {
  CHECK(parse("return { headset = { backend = 'openxr', connect = false } }", HEADSET_BACKEND_OPENXR, false, NULL, 0));
  CHECK(parse("return { headset = { backend = 'openvr', connect = true } }", HEADSET_BACKEND_OPENVR, true, NULL, 0));
  CHECK(parse("return { headset = { backend = 'auto' } }", HEADSET_BACKEND_AUTO, true, NULL, 0));
  return true;
}

static bool invalidBackend(void) {
  const char* values[] = { "'invalid'", "'OPENXR'", "'openxr\\0extra'", "false", "{}", "42" };
  for (size_t i = 0; i < COUNTOF(values); i++) {
    lua_State* L = luaL_newstate();
    CHECK(L);
    luaL_openlibs(L);
    char script[128];
    snprintf(script, sizeof(script), "return { headset = { backend = %s } }", values[i]);
    bool loaded = luax_loadbufferx(L, script, strlen(script), "invalid backend", "t") == 0 && lua_pcall(L, 0, 1, 0) == 0;
    initCount = 0;
    int status = 0;
    if (loaded) {
      lua_setfield(L, LUA_REGISTRYINDEX, "_lovrconf");
      lua_pushcfunction(L, luaopen_lovr_headset);
      status = lua_pcall(L, 0, 1, 0);
    }
    bool rejected = loaded && status != 0 && initCount == 0;
    luax_close(L);
    CHECK(rejected);
  }
  return true;
}

static bool extensions(void) {
  static const char expected[] = "XR_first\0XR_second";
  CHECK(parse("return { headset = { extensions = { 'XR_first', 'XR_second' } } }", HEADSET_BACKEND_OPENXR, true, expected, sizeof(expected)));
  CHECK(parse("return { headset = { extensions = {} } }", HEADSET_BACKEND_OPENXR, true, NULL, 0));
  return true;
}

static bool supersampleCase(const char* setup, const char* assertions, bool succeeds) {
  lua_State* L = luaL_newstate();
  CHECK(L);
  luaL_openlibs(L);
  lua_pushcfunction(L, luaopen_lovr_headset);
  lua_setglobal(L, "openHeadset");
  lua_pushcfunction(L, l_lovrHeadsetResolveSupersample);
  lua_setglobal(L, "resolve");
  lua_pushcfunction(L, l_lovrHeadsetRecoverSupersample);
  lua_setglobal(L, "recover");
  infoCalls = setCalls = 0;
  scale = 0.f;
  CHECK(luax_loadbufferx(L, setup, strlen(setup), "supersample setup", "t") == 0);
  CHECK(lua_pcall(L, 0, 1, 0) == 0);
  lua_setfield(L, LUA_REGISTRYINDEX, "_lovrconf");
  lua_getglobal(L, "openHeadset");
  CHECK(lua_pcall(L, 0, 1, 0) == 0);
  lua_pop(L, 1);
  CHECK(luax_loadbufferx(L, assertions, strlen(assertions), "supersample assertions", "t") == 0);
  int status = lua_pcall(L, 0, 0, 0);
  if ((status == 0) != succeeds) fprintf(stderr, "supersample: %s\n", status ? lua_tostring(L, -1) : "unexpected success");
  luax_close(L);
  CHECK((status == 0) == succeeds);
  return true;
}

static bool supersamplePolicy(void) {
  infoResult = setResult = true;
  connected = true;
  resolutionInfo = (HeadsetResolutionInfo) { "openvr", "Test headset", 2048, 1024 };
  CHECK(supersampleCase("return { headset = { supersample = function(i) calls = (calls or 0) + 1; "
    "assert(i.backend == 'openvr' and i.model == 'Test headset' and i.recommendedWidth == 2048 and i.recommendedHeight == 1024); return 1.5 end } }",
    "assert(resolve() == 1.5); assert(resolve() == 1.5); assert(calls == 1)", true));
  CHECK(infoCalls == 1 && setCalls == 1 && scale == 1.5f && captured.supersample == 1.f);
  CHECK(supersampleCase("conf = { headset = { supersample = function() return 1.1 end } }; policy = conf.headset.supersample; return conf",
    "local value = resolve(); assert(value == resolve() and conf.headset.supersample == policy)", true));
  CHECK(infoCalls == 1 && setCalls == 1 && scale == 1.1f);
  resolutionInfo = (HeadsetResolutionInfo) { 0 };
  CHECK(supersampleCase("return { headset = { supersample = function(i) "
    "assert(i.backend == nil and i.model == nil and i.recommendedWidth == nil and i.recommendedHeight == nil); return nil end } }",
    "assert(resolve() == 1 and resolve() == 1)", true));
  CHECK(infoCalls == 1 && setCalls == 1 && scale == 1.f);
  resolutionInfo = (HeadsetResolutionInfo) { "openxr", NULL, 400, 0 };
  CHECK(supersampleCase("return { headset = { supersample = function(i) "
    "assert(i.backend == 'openxr' and i.model == nil and i.recommendedWidth == 400 and i.recommendedHeight == nil); return 2 end } }",
    "resolve()", true));
  CHECK(infoCalls == 1 && setCalls == 1 && scale == 2.f);
  infoResult = false;
  CHECK(supersampleCase("return { headset = { supersample = function() error('must not run') end } }",
    "local ok, err = pcall(resolve); assert(not ok and string.find(err, 'resolution info failed')); "
    "ok, err = pcall(resolve); assert(not ok and string.find(err, 'resolution info failed'))", true));
  CHECK(infoCalls == 2 && setCalls == 0);
  infoResult = true;
  setResult = false;
  CHECK(supersampleCase("return { headset = { supersample = function() return 2 end } }",
    "local ok, err = pcall(resolve); assert(not ok and string.find(err, 'supersample set failed')); "
    "ok, err = pcall(resolve); assert(not ok and string.find(err, 'supersample set failed')); ok, err = pcall(recover); assert(not ok and string.find(err, 'supersample set failed'))", true));
  CHECK(infoCalls == 2 && setCalls == 3);
  setResult = true;
  const char* invalid[] = { "0", "-1", "math.huge", "-math.huge", "0/0", "1e100", "1e-100", "'2'", "true", "{}" };
  for (size_t i = 0; i < COUNTOF(invalid); i++) {
    char setup[256];
    snprintf(setup, sizeof(setup), "return { headset = { supersample = function() return %s end } }", invalid[i]);
    CHECK(supersampleCase(setup, "resolve()", false));
    CHECK(infoCalls == 1 && setCalls == 0);
  }
  CHECK(supersampleCase("return { headset = { supersample = function() error('policy failure') end } }",
    "local ok, err = pcall(resolve); assert(not ok and string.find(err, 'policy failure')); "
    "assert(recover() == 1 and resolve() == 1)", true));
  CHECK(infoCalls == 1 && setCalls == 1 && scale == 1.f);
  CHECK(supersampleCase("conf = { headset = { supersample = function() error('first failure') end } }; return conf",
    "local ok, err = pcall(recover); assert(not ok and string.find(err, 'failed resolution')); "
    "ok, err = pcall(resolve); assert(not ok and string.find(err, 'first failure')); "
    "conf.headset.supersample = function() return 1.5 end; assert(resolve() == 1.5 and resolve() == 1.5); "
    "ok, err = pcall(recover); assert(not ok and string.find(err, 'failed resolution'))", true));
  CHECK(infoCalls == 2 && setCalls == 1 && scale == 1.5f);
  CHECK(supersampleCase("return { headset = { supersample = function() resolve(); return 2 end } }",
    "local ok, err = pcall(resolve); assert(not ok and string.find(err, 'in progress')); "
    "ok, err = pcall(resolve); assert(not ok and string.find(err, 'in progress'))", true));
  CHECK(infoCalls == 2 && setCalls == 0);
  const char* statics[] = { "true", "false", "1.25", "nil" };
  const float expected[] = { 2.f, 1.f, 1.25f, 1.f };
  for (size_t i = 0; i < COUNTOF(statics); i++) {
    char setup[128];
    snprintf(setup, sizeof(setup), "conf = { headset = { supersample = %s } }; return conf", statics[i]);
    char assertions[256];
    snprintf(assertions, sizeof(assertions), "conf.headset.supersample = 9; assert(resolve() == %g); conf.headset.supersample = function() error('late') end; assert(resolve() == %g)", expected[i], expected[i]);
    CHECK(supersampleCase(setup, assertions, true));
    CHECK(infoCalls == 0 && setCalls == 0 && captured.supersample == expected[i]);
  }
  CHECK(supersampleCase("return nil", "assert(resolve() == 1 and resolve() == 1)", true));
  CHECK(infoCalls == 0 && setCalls == 0);
  return true;
}

#ifdef LOVR_TEST_WEB_SUPERSAMPLE
static bool webSupersamplePolicy(void) {
  infoResult = setResult = true;
  connected = true;
  resolutionInfo = (HeadsetResolutionInfo) { 0 };
  const char* values[] = { "nil", "1" };
  for (size_t i = 0; i < COUNTOF(values); i++) {
    char setup[256];
    snprintf(setup, sizeof(setup), "return { headset = { supersample = function() calls = (calls or 0) + 1; return %s end } }", values[i]);
    CHECK(supersampleCase(setup, "assert(resolve() == 1 and resolve() == 1 and calls == 1)", true));
    CHECK(infoCalls == 1 && setCalls == 1 && scale == 1.f);
  }
  setResult = false;
  CHECK(supersampleCase("return { headset = { supersample = function() calls = (calls or 0) + 1; return 1.5 end } }",
    "local ok, err = pcall(resolve); assert(not ok and string.find(err, 'headset supersample policy: non%-unit scale is not supported on web')); "
    "ok, err = pcall(resolve); assert(not ok and string.find(err, 'non%-unit scale') and calls == 2)", true));
  CHECK(infoCalls == 2 && setCalls == 0);
  CHECK(supersampleCase("return { headset = { supersample = 1.25 } }", "assert(resolve() == 1.25 and resolve() == 1.25)", true));
  CHECK(infoCalls == 0 && setCalls == 0 && captured.supersample == 1.25f);
  CHECK(supersampleCase("return { headset = { supersample = true } }", "assert(resolve() == 2 and resolve() == 2)", true));
  CHECK(infoCalls == 0 && setCalls == 0 && captured.supersample == 2.f);
  return true;
}
#endif

static bool loadBoot(lua_State* L) {
  FILE* file = fopen(LOVR_TEST_BOOT_PATH, "rb");
  CHECK(file);
  CHECK(fseek(file, 0, SEEK_END) == 0);
  long length = ftell(file);
  CHECK(length >= 0 && fseek(file, 0, SEEK_SET) == 0);
  char* source = malloc((size_t) length + 1);
  CHECK(source);
  size_t read = fread(source, 1, (size_t) length, file);
  int closeResult = fclose(file);
  if (read != (size_t) length || closeResult != 0) {
    free(source);
    CHECK(false);
  }
  const char* anchor = "  require((main:gsub('%.luau?$', '')))";
  const char* instrumentation = "  traceObserved = true; traceFactor = resolvedHeadsetSupersample\n";
  char* insertion = strstr(source, anchor);
  CHECK(insertion);
  size_t prefix = (size_t) (insertion - source);
  size_t extra = strlen(instrumentation);
  char* instrumented = malloc((size_t) length + extra + 1);
  CHECK(instrumented);
  memcpy(instrumented, source, prefix);
  memcpy(instrumented + prefix, instrumentation, extra);
  memcpy(instrumented + prefix + extra, insertion, (size_t) length - prefix);
  int status = luax_loadbufferx(L, instrumented, (size_t) length + extra, "@boot.lua", "t");
  free(instrumented);
  free(source);
  if (status) fprintf(stderr, "boot load: %s\n", lua_tostring(L, -1));
  CHECK(status == 0);
  return true;
}

static bool bootSequence(void) {
  const char* setup =
    "events = {}; calls = 0; arg = { 'project' }; local lovr = {} "
    "package.loaded.lovr = lovr; lovr._setConf = setConf "
    "package.preload['lovr.headset'] = openHeadset "
    "package.loaded['lovr.filesystem'] = { getBundlePath = function() end, "
    "mount = function() return true end, setSource = function() end, "
    "isFile = function(p) return p == 'conf.lua' or p == 'main.lua' end, "
    "getRealDirectory = function() return 'project' end, setIdentity = function() end } "
    "package.preload.conf = function() lovr.conf = function(c) "
    "for k in pairs(c.modules) do c.modules[k] = false end "
    "c.modules.headset = not disabled; c.modules.graphics = true; c.headset.connect = connect; c.headset.start = false; "
    "c.headset.supersample = function(i) calls = calls + 1; table.insert(events, 'policy'); "
    "if expectConnected then assert(i.backend == 'openvr' and i.model == 'Test headset' and i.recommendedWidth == 2048 and i.recommendedHeight == 1024) "
    "else assert(i.backend == nil and i.model == nil and i.recommendedWidth == nil and i.recommendedHeight == nil) end; "
    "if fail then error('policy failure') end; return 1.5 end; "
    "if override ~= nil then c.headset.supersample = override; c.headset.dynamicresolution = true end end end "
    "package.loaded['lovr.graphics'] = { initialize = function() table.insert(events, 'graphics') end } "
    "package.preload.main = function() table.insert(events, 'main') end";
  const char* checks[] = {
    "connect = true; expectConnected = true; lovr.boot(); assert(table.concat(events, ',') == 'connect,policy,graphics,main'); "
      "lovr.headset.connect(); lovr.headset._resolveSupersample(); assert(calls == 1)",
    "connect = true; lovr.boot(); assert(table.concat(events, ',') == 'connect,policy,graphics,main' and calls == 1)",
    "connect = false; lovr.boot(); assert(table.concat(events, ',') == 'policy,graphics,main' and calls == 1)",
    "connect = true; override = 1.25; lovr.boot(); assert(table.concat(events, ',') == 'connect,graphics,main' and calls == 0)",
    "connect = true; override = false; lovr.boot(); assert(table.concat(events, ',') == 'connect,graphics,main' and calls == 0)",
    "disabled = true; lovr.boot(); assert(table.concat(events, ',') == 'graphics,main' and calls == 0)",
    "connect = true; fail = true; local ok, err = pcall(lovr.boot); assert(not ok and string.find(err, 'policy failure')); "
      "assert(table.concat(events, ',') == 'connect,policy' and calls == 1); "
      "ok, err = pcall(lovr.headset._resolveSupersample); assert(not ok and string.find(err, 'policy failure'))",
    "connect = true; lovr._recoverHeadsetSupersample = function(e, ready) if ready then completed = true else failure = e end end; lovr.boot(); "
      "assert(completed and string.find(failure, 'supersample set failed')); assert(table.concat(events, ',') == 'connect,policy,graphics,main'); "
      "assert(lovr.headset._resolveSupersample() == 1)",
    "connect = true; lovr._recoverHeadsetSupersample = function(e, ready) if ready then completed = true else failure = e end end; "
      "local ok, err = pcall(lovr.boot); assert(not ok and string.find(err, 'supersample set failed') and string.find(failure, 'supersample set failed') and not completed); "
      "assert(table.concat(events, ',') == 'connect,policy')"
  };
  for (size_t i = 0; i < COUNTOF(checks); i++) {
    lua_State* L = luaL_newstate();
    CHECK(L);
    luaL_openlibs(L);
    lua_pushcfunction(L, luaopen_lovr_headset);
    lua_setglobal(L, "openHeadset");
    lua_pushcfunction(L, luax_setconf);
    lua_setglobal(L, "setConf");
    connected = false;
    connectionResult = i == 0;
    connectionCalls = infoCalls = setCalls = initCount = 0;
    infoResult = setResult = true;
    rejectNonunit = i == 7;
    if (i == 8) setResult = false;
    scale = 0.f;
    resolutionInfo = (HeadsetResolutionInfo) { "openvr", "Test headset", 2048, 1024 };
    CHECK(luax_loadbufferx(L, setup, strlen(setup), "boot setup", "t") == 0 && lua_pcall(L, 0, 0, 0) == 0);
    CHECK(loadBoot(L) && lua_pcall(L, 0, 1, 0) == 0);
    lua_pop(L, 1);
    CHECK(luax_loadbufferx(L, checks[i], strlen(checks[i]), "boot sequence", "t") == 0);
    bootState = L;
    int status = lua_pcall(L, 0, 0, 0);
    bootState = NULL;
    if (!status && i != 6 && i != 8) {
      lua_getglobal(L, "traceObserved");
      CHECK(lua_toboolean(L, -1));
      lua_pop(L, 1);
      lua_getglobal(L, "traceFactor");
      if (i == 5) {
        CHECK(lua_isnil(L, -1));
      } else {
        CHECK(lua_isnumber(L, -1));
        CHECK(lua_tonumber(L, -1) == (i <= 2 ? 1.5 : i == 3 ? 1.25 : 1.));
      }
      lua_pop(L, 1);
    }
    if (status) fprintf(stderr, "boot sequence %zu: %s\n", i, lua_tostring(L, -1));
    luax_close(L);
    CHECK(status == 0);
    CHECK(connectionCalls == (i == 0 ? 2 : (i == 1 || i == 3 || i == 4 || i >= 6)));
    CHECK(initCount == (i != 5));
    CHECK(infoCalls == (i == 0 || i == 1 || i == 2 || i >= 7) + (i == 6 ? 2 : 0));
    CHECK(setCalls == (i >= 7 ? 2 : (i == 0 || i == 1 || i == 2)));
    if (i <= 2) CHECK(scale == 1.5f && captured.supersample == 1.f);
    if (i == 3) CHECK(captured.supersample == 1.25f && captured.dynamicResolution);
    if (i == 4) CHECK(captured.supersample == 1.f && captured.dynamicResolution);
  }
  return true;
}

static bool bootModuleLoadFailure(void) {
  const char* setup =
    "arg = { 'project' }; local lovr = {}; package.loaded.lovr = lovr; lovr._setConf = setConf "
    "package.loaded['lovr.filesystem'] = { getBundlePath = function() end, "
    "mount = function() return true end, setSource = function() end, "
    "isFile = function(p) return p == 'conf.lua' or p == 'main.lua' end, "
    "getRealDirectory = function() return 'project' end, setIdentity = function() end } "
    "package.preload.conf = function() lovr.conf = function(c) "
    "for k in pairs(c.modules) do c.modules[k] = false end; c.modules.audio = true end end "
    "package.preload.main = function() mainLoaded = true end ";
  const char* checks[] = {
    "failure = setmetatable({}, { __tostring = function() return 'object failure' end }); expected = 'object failure'",
    "failure = 'string failure'; expected = 'string failure'",
    "failure = false; expected = 'false'",
    "failure = nil; expected = 'nil'"
  };
  const char* run =
    "lovr.log = function(message, level) logMessage = message; logLevel = level end; "
    "package.preload['lovr.audio'] = function() error(failure, 0) end; lovr.boot(); "
    "assert(logMessage == 'Could not load module \"audio\": ' .. expected and logLevel == 'warn'); "
    "assert(mainLoaded and lovr.audio == nil)";
  for (size_t i = 0; i < COUNTOF(checks); i++) {
    lua_State* L = luaL_newstate();
    CHECK(L);
    luaL_openlibs(L);
    lua_pushcfunction(L, luax_setconf);
    lua_setglobal(L, "setConf");
    CHECK(luax_loadbufferx(L, setup, strlen(setup), "boot setup", "t") == 0 && lua_pcall(L, 0, 0, 0) == 0);
    CHECK(loadBoot(L) && lua_pcall(L, 0, 1, 0) == 0);
    lua_pop(L, 1);
    CHECK(luax_loadbufferx(L, checks[i], strlen(checks[i]), "failure setup", "t") == 0 && lua_pcall(L, 0, 0, 0) == 0);
    CHECK(luax_loadbufferx(L, run, strlen(run), "module failure", "t") == 0);
    int status = lua_pcall(L, 0, 0, 0);
    if (status) fprintf(stderr, "boot module failure %zu: %s\n", i, lua_tostring(L, -1));
    luax_close(L);
    CHECK(status == 0);
  }
  lua_State* L = luaL_newstate();
  CHECK(L);
  luaL_openlibs(L);
  lua_pushcfunction(L, luax_setconf);
  lua_setglobal(L, "setConf");
  CHECK(luax_loadbufferx(L, setup, strlen(setup), "boot setup", "t") == 0 && lua_pcall(L, 0, 0, 0) == 0);
  CHECK(loadBoot(L) && lua_pcall(L, 0, 1, 0) == 0);
  lua_pop(L, 1);
  const char* badString =
    "failure = setmetatable({}, { __tostring = function() error('conversion failed') end }); "
    "package.preload['lovr.audio'] = function() error(failure, 0) end; "
    "local ok, err = pcall(lovr.boot); assert(not ok and string.find(err, 'conversion failed')); assert(not mainLoaded)";
  CHECK(luax_loadbufferx(L, badString, strlen(badString), "bad tostring", "t") == 0);
  int status = lua_pcall(L, 0, 0, 0);
  if (status) fprintf(stderr, "boot module failure conversion: %s\n", lua_tostring(L, -1));
  luax_close(L);
  CHECK(status == 0);
  return true;
}

static bool recenterBindings(void) {
  lua_State* L = luaL_newstate();
  CHECK(L);
  luaL_openlibs(L);
  const char* statuses[] = { "available", "unsupported", "untracked", "unavailable" };
  for (unsigned i = 0; i < COUNTOF(statuses); i++) {
    recenterStatus = (HeadsetRecenterStatus) i;
    lua_pushcfunction(L, l_lovrHeadsetGetRecenterStatus);
    CHECK(lua_pcall(L, 0, 1, 0) == 0);
    CHECK(!strcmp(lua_tostring(L, -1), statuses[i]));
    lua_pop(L, 1);
    recenters = 0;
    recenterResult = true;
    lua_pushcfunction(L, l_lovrHeadsetRecenter);
    CHECK(lua_pcall(L, 0, 1, 0) == 0);
    CHECK(lua_toboolean(L, -1) == (i == HEADSET_RECENTER_AVAILABLE));
    CHECK(recenters == (i == HEADSET_RECENTER_AVAILABLE));
    lua_pop(L, 1);
  }
  recenterStatus = HEADSET_RECENTER_AVAILABLE;
  recenterResult = false;
  lua_pushcfunction(L, l_lovrHeadsetRecenter);
  CHECK(lua_pcall(L, 0, 1, 0) != 0);
  CHECK(strstr(lua_tostring(L, -1), "runtime operation failed"));
  luax_close(L);
  return true;
}

int main(int argc, char** argv) {
  const NativeTest tests[] = {
#ifdef LOVR_TEST_WEB_SUPERSAMPLE
    { "headset.config.web-supersample-policy", webSupersamplePolicy }
#else
    { "headset.config.defaults", defaults },
    { "headset.config.backends", backends },
    { "headset.config.invalid-backend", invalidBackend },
    { "headset.config.extensions", extensions },
    { "headset.config.supersample-policy", supersamplePolicy },
    { "headset.config.boot-sequence", bootSequence },
    { "headset.config.boot-module-load-failure", bootModuleLoadFailure },
    { "headset.recenter.bindings", recenterBindings }
#endif
  };
  return nativeRunTests(argc, argv, tests, COUNTOF(tests));
}
